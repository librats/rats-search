#include "services/p2p_store.h"

#include "net/p2p_transport.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

// Include librats headers. Neutralise Qt's keyword macros across them (librats'
// EventBus::emit collides with `emit`, and the others are ordinary identifiers).
#pragma push_macro("emit")
#pragma push_macro("slots")
#pragma push_macro("signals")
#undef emit
#undef slots
#undef signals
#ifdef RATS_STORAGE
#include "librats/storage/storage.h"
#include <degitx/json/parse.hpp>
#include <degitx/json/value.hpp>
#include <degitx/json/writer.hpp>
#endif
#pragma pop_macro("signals")
#pragma pop_macro("slots")
#pragma pop_macro("emit")

namespace rats::service {

// ============================================================================
// Constructor / Destructor
// ============================================================================

P2PStore::P2PStore(net::P2PTransport* transport, QObject* parent) : QObject(parent), transport_(transport)
{
    qRegisterMetaType<rats::service::StoredRecord>("rats::service::StoredRecord");
    setupStorageCallbacks();
    qInfo() << "[P2PStore] initialized";
}

P2PStore::~P2PStore()
{
    qInfo() << "[P2PStore] destroyed";
}

// ============================================================================
// Availability and Status
// ============================================================================

bool P2PStore::isAvailable() const
{
#ifdef RATS_STORAGE
    return transport_ && transport_->storage() != nullptr;
#else
    return false;
#endif
}

QString P2PStore::ourPeerId() const
{
    if (!transport_) {
        return QString();
    }
    return transport_->ourPeerId();
}

// ============================================================================
// Generic Store Operations
// ============================================================================

bool P2PStore::put(const QString& key, const QJsonObject& obj)
{
#ifdef RATS_STORAGE
    if (!isAvailable()) {
        qWarning() << "[P2PStore] Storage not available";
        return false;
    }

    auto* storage = transport_->storage();

    // Convert to a librats JSON value
    QJsonDocument doc(obj);
    const std::string jsonStr = doc.toJson(QJsonDocument::Compact).toStdString();

    auto data = degitx::json::parse(jsonStr);
    if (!data) {
        qWarning() << "[P2PStore] Failed to parse JSON:" << QString::fromStdString(data.error().message());
        return false;
    }

    // Add metadata
    (*data)["_key"] = key.toStdString();
    (*data)["_peerId"] = ourPeerId().toStdString();
    (*data)["_timestamp"] = static_cast<int64_t>(QDateTime::currentMSecsSinceEpoch());

    if (const librats::Status stored = storage->put_json(key.toStdString(), *data); !stored) {
        qWarning() << "[P2PStore] Failed to store" << key << ":" << QString::fromStdString(stored.error().message());
        return false;
    }

    qDebug() << "[P2PStore] Stored record with key:" << key;

    StoredRecord record;
    record.key = key;
    record.type = obj["type"].toString();
    record.data = obj;
    record.peerId = ourPeerId();
    record.timestamp = QDateTime::currentMSecsSinceEpoch();

    emit recordStored(record, false);
    return true;
#else
    Q_UNUSED(key);
    Q_UNUSED(obj);
    qWarning() << "[P2PStore] Storage feature not enabled (RATS_STORAGE not defined)";
    return false;
#endif
}

QList<StoredRecord> P2PStore::find(const QString& indexPrefix) const
{
    QList<StoredRecord> results;

#ifdef RATS_STORAGE
    if (!isAvailable()) {
        return results;
    }

    auto* storage = transport_->storage();

    // Get all keys with the index prefix
    std::vector<std::string> keys = storage->keys_with_prefix(indexPrefix.toStdString());

    for (const auto& key : keys) {
        const std::optional<degitx::json::Value> json = storage->get_json(key);
        if (!json) {
            continue;
        }

        // Records come from any peer, so one without a type is skipped, not trusted.
        const std::optional<std::string> type = json->get("type").get<std::string>();
        if (!type) {
            qWarning() << "[P2PStore] Skipping a record without a type:" << QString::fromStdString(key);
            continue;
        }

        StoredRecord record;
        record.key = QString::fromStdString(key);
        record.type = QString::fromStdString(*type);
        record.peerId = QString::fromStdString(std::string(json->value("_peerId", "")));
        record.timestamp = json->value("_timestamp", qint64 { 0 });

        // Convert to QJsonObject
        const std::string jsonStr = degitx::json::write(*json);
        record.data = QJsonDocument::fromJson(QByteArray::fromStdString(jsonStr)).object();

        results.append(record);
    }
#else
    Q_UNUSED(indexPrefix);
#endif

    return results;
}

bool P2PStore::has(const QString& key) const
{
#ifdef RATS_STORAGE
    if (!isAvailable()) {
        return false;
    }
    return transport_->storage()->has(key.toStdString());
#else
    Q_UNUSED(key);
    return false;
#endif
}

// ============================================================================
// Private Methods
// ============================================================================

void P2PStore::setupStorageCallbacks()
{
#ifdef RATS_STORAGE
    if (!transport_ || !transport_->storage()) {
        return;
    }

    auto* storage = transport_->storage();

    // Emit recordStored when a remote record arrives. Local changes are already
    // signalled from store().
    storage->set_change_callback([this](const librats::StorageChangeEvent& event) {
        if (!event.is_remote) {
            return;
        }

        const std::string jsonStr(event.new_data.begin(), event.new_data.end());
        const auto data = degitx::json::parse(jsonStr);
        if (!data) {
            qWarning() << "[P2PStore] Failed to process storage change:"
                       << QString::fromStdString(data.error().message());
            return;
        }

        StoredRecord record;
        record.key = QString::fromStdString(event.key);
        record.type = QString::fromStdString(std::string(data->value("type", "")));
        record.peerId = QString::fromStdString(event.origin_peer_id);
        record.timestamp = static_cast<qint64>(event.timestamp_ms);
        record.data = QJsonDocument::fromJson(QByteArray::fromStdString(jsonStr)).object();

        emit recordStored(record, true);
    });

    storage->set_sync_complete_callback([](bool success, const std::string& error) {
        const QString errorMsg = QString::fromStdString(error);
        qInfo() << "[P2PStore] Sync completed, success:" << success
                << (errorMsg.isEmpty() ? "" : ", error: " + errorMsg);
    });

    qInfo() << "[P2PStore] Storage callbacks set up";
#endif
}

} // namespace rats::service
