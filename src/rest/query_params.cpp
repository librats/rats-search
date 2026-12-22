#include "rest/query_params.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QUrl>
#include <QUrlQuery>

namespace rats::rest {

namespace {

// Coerce a raw query-string value into the most specific JSON type it looks
// like (object/array, number, bool, otherwise string) — matches the legacy
// behavior.
QJsonValue coerceQueryValue(const QString& value)
{
    if ((value.startsWith('{') && value.endsWith('}')) || (value.startsWith('[') && value.endsWith(']'))) {
        const QJsonDocument doc = QJsonDocument::fromJson(value.toUtf8());
        if (!doc.isNull()) {
            return doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object());
        }
    }

    bool ok = false;
    const int intVal = value.toInt(&ok);
    if (ok) {
        return QJsonValue(intVal);
    }

    if (value.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0) {
        return QJsonValue(true);
    }
    if (value.compare(QStringLiteral("false"), Qt::CaseInsensitive) == 0) {
        return QJsonValue(false);
    }

    return QJsonValue(value);
}

} // namespace

QJsonObject parseQueryParams(const QUrl& url)
{
    // QUrlQuery leaves '+' alone, so it is turned into a space here - on the still
    // encoded string, where a literal plus is %2B and cannot be mistaken for one.
    QString encoded = url.query(QUrl::FullyEncoded);
    encoded.replace(QLatin1Char('+'), QLatin1String("%20"));

    // FullyDecoded is not the default: without it escapes such as %3A stay as they are.
    const auto items = QUrlQuery(encoded).queryItems(QUrl::FullyDecoded);

    QJsonObject params;
    for (const auto& item : items) {
        params[item.first] = coerceQueryValue(item.second);
    }
    return params;
}

} // namespace rats::rest
