#include "net/swarm_scraper.h"

#include <QDebug>

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// librats' BitTorrent headers use `emit`/`slots`/`signals` as ordinary
// identifiers, which collide with Qt's keyword macros — neutralise them across
// the includes.
#pragma push_macro("emit")
#pragma push_macro("slots")
#pragma push_macro("signals")
#undef emit
#undef slots
#undef signals
#include "librats/bittorrent/tracker.h"
#include "librats/bittorrent/types.h"

#include <degitx/async/loop_thread.hpp>
#include <degitx/async/task.hpp>
#include <degitx/async/task_scope.hpp>
#include <degitx/async/thread_pool.hpp>
#pragma pop_macro("signals")
#pragma pop_macro("slots")
#pragma pop_macro("emit")

namespace rats::net {

namespace {
namespace bt = librats::bittorrent;
namespace async = degitx::async;

// Port announced to trackers. We never accept connections here, so any valid
// BitTorrent port works — trackers only echo it back in their swarm accounting.
constexpr int kAnnouncePort = 6881;

// A small set of well-known public trackers, used when a caller supplies none.
// The librats core no longer bundles a default list, so we keep one here.
const std::vector<std::string> kDefaultTrackers = {
    "udp://tracker.opentrackr.org:1337/announce",
    "udp://open.tracker.cl:1337/announce",
    "udp://tracker.openbittorrent.com:6969/announce",
    "udp://exodus.desync.com:6969/announce",
    "udp://tracker.torrent.eu.org:451/announce",
    "udp://open.demonii.com:1337/announce",
    "udp://explodie.org:6969/announce",
    "udp://tracker.evergarden.uk:1914/announce",
    "udp://tracker.moeking.me:6969/announce",
};

// One hash being asked of every tracker at once. The answers merge into the best of
// them, and the announce that drops `remaining` to zero reports it. Only the loop's
// thread touches this once the announces have started.
struct Scrape {
    QString infoHash;
    bt::TrackerRequest request;
    std::size_t remaining = 0;
    bool success = false;
    int seeders = 0;
    int leechers = 0;
};
} // namespace

// The declaration order is the teardown order in reverse: the tasks go first, and the
// loop last, since a name lookup that is under way still posts its answer to it.
struct SwarmScraper::Announcer {
    Announcer(SwarmScraper* scraper, std::unique_ptr<async::LoopThread> loopThread,
        std::unique_ptr<async::ThreadPool> lookupPool)
        : owner(scraper)
        , thread(std::move(loopThread))
        , lookups(std::move(lookupPool))
        , trackers(thread->loop(), *lookups, std::chrono::milliseconds(kTimeoutMs))
        , tasks(thread->loop())
    {
    }

    ~Announcer()
    {
        // With its thread joined the loop is ours: cancel what is left and run it to its end.
        static_cast<void>(thread->stop());
        tasks.request_stop();
        while (tasks.size() > 0) {
            static_cast<void>(thread->loop().run_once());
        }
    }

    static std::unique_ptr<Announcer> create(SwarmScraper* scraper)
    {
        auto thread = async::LoopThread::create({ .name = "swarm-scraper" });
        if (!thread) {
            qWarning() << "SwarmScraper: no event loop:" << QString::fromStdString(thread.error().message());
            return nullptr;
        }
        auto lookups = async::ThreadPool::create({ .workers = kLookupThreads, .name = "swarm-dns" });
        if (!lookups) {
            qWarning() << "SwarmScraper: no lookup threads:" << QString::fromStdString(lookups.error().message());
            return nullptr;
        }
        auto announcer = std::make_unique<Announcer>(scraper, std::move(*thread), std::move(*lookups));
        if (const auto started = announcer->thread->start(); !started) {
            qWarning() << "SwarmScraper: no loop thread:" << QString::fromStdString(started.error().message());
            return nullptr;
        }
        return announcer;
    }

    // Any thread.
    void start(std::shared_ptr<Scrape> scrape)
    {
        thread->loop().post([this, scrape = std::move(scrape)]() {
            for (const std::string& url : kDefaultTrackers) {
                tasks.spawn(announce(url, scrape));
            }
        });
    }

    // Announce to a single tracker to read the torrent's seeder/leecher counts. An
    // announce with numwant=0 doubles as a scrape: the tracker still reports the
    // swarm counts (BEP 3 complete/incomplete, BEP 15 seeders/leechers).
    async::Task<void> announce(std::string url, std::shared_ptr<Scrape> scrape)
    {
        const auto answer = co_await trackers.ask(std::move(url), scrape->request);
        if (answer) {
            const int seeders = static_cast<int>(answer->complete);
            if (!scrape->success || seeders > scrape->seeders) {
                scrape->success = true;
                scrape->seeders = seeders;
                scrape->leechers = static_cast<int>(answer->incomplete);
            }
        }

        // Last tracker for this hash done → report back on the scraper's thread.
        if (--scrape->remaining == 0) {
            QMetaObject::invokeMethod(
                owner,
                [scraper = owner, infoHash = scrape->infoHash, success = scrape->success, seeders = scrape->seeders,
                    leechers = scrape->leechers]() {
                    // Completed downloads are not reported by an announce.
                    scraper->onScrapeFinished(infoHash, success, seeders, leechers, 0);
                },
                Qt::QueuedConnection);
        }
    }

    SwarmScraper* owner;
    std::unique_ptr<async::LoopThread> thread;
    std::unique_ptr<async::ThreadPool> lookups;
    bt::Trackers trackers;
    async::TaskScope tasks;
};

// ============================================================================
// Constructor / Destructor
// ============================================================================

SwarmScraper::SwarmScraper(QObject* parent)
    : QObject(parent), queue_({ kMaxConcurrent, kInteractiveSlots, kMaxQueued, kCooldownSecs, kRetrySecs })
{
}

SwarmScraper::~SwarmScraper()
{
    stop();
}

void SwarmScraper::stop()
{
    stopping_ = true;
    queue_.clear();
    announcer_.reset();
}

// ============================================================================
// Public Methods
// ============================================================================

bool SwarmScraper::requestScrape(const QString& infoHash, ScrapePriority priority)
{
    if (stopping_) {
        return false; // shutting down — accept no new work
    }

    if (infoHash.length() != kInfoHashHexLength) {
        qWarning() << "SwarmScraper: ignoring invalid info-hash" << infoHash;
        return false;
    }

    switch (queue_.submit(infoHash, priority)) {
    case ScrapeQueue::Outcome::Started:
        startScrape(infoHash);
        return true;
    case ScrapeQueue::Outcome::Queued:
    case ScrapeQueue::Outcome::Running:
        return true;
    case ScrapeQueue::Outcome::CoolingDown:
        return false;
    }
    return false;
}

// ============================================================================
// Private Methods
// ============================================================================

void SwarmScraper::startScrape(const QString& infoHash)
{
    if (!announcer_) {
        announcer_ = Announcer::create(this);
    }
    const auto hash = bt::info_hash_from_hex(infoHash.toStdString());
    if (!announcer_ || !hash) {
        // Queued like any other outcome: finishing a hash may start the next one.
        QMetaObject::invokeMethod(
            this, [this, infoHash]() { onScrapeFinished(infoHash, false, 0, 0, 0); }, Qt::QueuedConnection);
        return;
    }

    // Different trackers see different swarm slices, so all are asked at once and the
    // best answer wins; a hash takes about one announce round however many there are.
    auto scrape = std::make_shared<Scrape>();
    scrape->infoHash = infoHash;
    scrape->remaining = kDefaultTrackers.size();
    scrape->request.info_hash = *hash;
    scrape->request.peer_id = bt::generate_peer_id();
    scrape->request.port = kAnnouncePort;
    scrape->request.event = bt::TrackerEvent::None;
    scrape->request.left = 0;
    scrape->request.numwant = 0; // counts only, no peer list
    announcer_->start(std::move(scrape));
}

void SwarmScraper::onScrapeFinished(const QString& infoHash, bool success, int seeders, int leechers, int completed)
{
    const QStringList next = queue_.finish(infoHash, success);

    if (success) {
        emit scraped(infoHash, seeders, leechers, completed);
    }

    if (!stopping_) {
        for (const QString& hash : next) {
            startScrape(hash);
        }
    }
}

} // namespace rats::net
