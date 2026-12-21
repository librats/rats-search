#ifndef RATS_NET_SWARM_SCRAPER_H
#define RATS_NET_SWARM_SCRAPER_H

#include "net/scrape_queue.h"

#include <QObject>
#include <QString>

#include <memory>

namespace rats::net {

// Announces to UDP/HTTP BitTorrent trackers to read a torrent's swarm counts
// (seeders / leechers / completed). Not to be confused with TrackerSiteScraper,
// which scrapes tracker *websites* for poster/description metadata.
//
// Pure transport-side helper: it only talks to trackers and emits results — it
// never touches the database. A higher-level service listens for scraped() and
// persists the values.
//
// The announces run as tasks on a private event loop; which hashes run, wait or
// are skipped is decided by a ScrapeQueue (concurrency cap, interactive priority,
// bounded backlog, per-hash cooldown). Lives on one thread: call it from there.
class SwarmScraper : public QObject {
    Q_OBJECT

public:
    explicit SwarmScraper(QObject* parent = nullptr);
    ~SwarmScraper() override;

    // Request a scrape of the built-in tracker list for a torrent. `infoHash`
    // must be a 40-char hex string. Non-blocking: on success scraped() is emitted
    // later on this object's thread. Returns whether a scrape is now running or
    // queued for the hash — false when it was answered recently (cooldown), is
    // invalid, or the scraper is stopping.
    bool requestScrape(const QString& infoHash, ScrapePriority priority = ScrapePriority::Background);

    // Stop scraping: reject any further requests, drop the queue, and cancel the
    // in-flight announces so none outlives this object (they report back to
    // `this`). Waits at most for a tracker name the system is still resolving.
    // Idempotent; safe to call from the destructor. Must be called on this
    // object's thread.
    void stop();

    static constexpr int kTimeoutMs = 15000; // 15 s per announce, once the name is resolved
    static constexpr int kCooldownSecs = 300; // 5 min after an answered scrape
    static constexpr int kRetrySecs = 60; // after a scrape no tracker answered
    static constexpr int kMaxConcurrent = 5; // concurrent background scrapes
    static constexpr int kInteractiveSlots = 2; // extra slots for interactive ones
    static constexpr int kMaxQueued = 500; // background backlog, oldest dropped

signals:
    // Emitted once, on success, with the best swarm counts seen across the
    // torrent's trackers. Not emitted when every tracker fails.
    void scraped(const QString& infoHash, int seeders, int leechers, int completed);

private:
    // Fan out to every default tracker, keep the best successful result, then
    // report it back on this object's thread via onScrapeFinished().
    void startScrape(const QString& infoHash);

    // Free the hash's slot, emit its result and launch whatever was waiting.
    void onScrapeFinished(const QString& infoHash, bool success, int seeders, int leechers, int completed);

    static constexpr int kInfoHashHexLength = 40; // 20-byte hash as hex
    static constexpr int kLookupThreads = 4; // resolving tracker names

    ScrapeQueue queue_;

    // The event loop the announces run on, with everything of librats' behind it.
    // Created by the first scrape, gone after stop().
    struct Announcer;
    std::unique_ptr<Announcer> announcer_;

    // Set by stop(): no scrape starts after it.
    bool stopping_ = false;
};

} // namespace rats::net

#endif // RATS_NET_SWARM_SCRAPER_H
