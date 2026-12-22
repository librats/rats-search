#ifndef RATS_REST_QUERY_PARAMS_H
#define RATS_REST_QUERY_PARAMS_H

#include <QJsonObject>

class QUrl;

namespace rats::rest {

// Turn the query string of a request URL into the parameters of a router call.
//
// Names and values are fully decoded the way clients encode them (curl
// --data-urlencode, URLSearchParams, Python's urlencode): every %XX escape, and
// '+' as a space. A literal plus has to arrive as %2B. Each value is then coerced
// into the most specific JSON type it looks like: object/array, int, bool,
// otherwise string.
QJsonObject parseQueryParams(const QUrl& url);

} // namespace rats::rest

#endif // RATS_REST_QUERY_PARAMS_H
