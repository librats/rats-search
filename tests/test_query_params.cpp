/**
 * @file test_query_params.cpp
 * @brief How the REST API reads parameters out of a request URL.
 */

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>
#include <QUrl>

#include "rest/query_params.h"

using rats::rest::parseQueryParams;

class TestQueryParams : public QObject {
    Q_OBJECT

private slots:
    void testDecoding_data();
    void testDecoding();
    void testDecodesNames();
    void testCoercesTypes();
    void testEncodedJson();
    void testNoQuery();
};

void TestQueryParams::testDecoding_data()
{
    QTest::addColumn<QString>("raw");
    QTest::addColumn<QString>("expected");

    QTest::newRow("unencoded path") << "C:/Downloads/a.torrent" << "C:/Downloads/a.torrent";
    QTest::newRow("encoded path") << "C%3A%2FDownloads%2Fa.torrent" << "C:/Downloads/a.torrent";
    QTest::newRow("encoded backslashes") << "C%3A%5CDownloads%5Ca.torrent" << "C:\\Downloads\\a.torrent";
    QTest::newRow("plus is a space") << "My+Files" << "My Files";
    QTest::newRow("%20 is a space") << "My%20Files" << "My Files";
    QTest::newRow("%2B is a plus") << "C%2B%2B+book" << "C++ book";
    QTest::newRow("encoded separators") << "a%26b%3Dc%23d" << "a&b=c#d";
    QTest::newRow("encoded percent") << "100%25" << "100%";
    QTest::newRow("decoded only once") << "%253A" << "%3A";
    QTest::newRow("cyrillic") << "%D0%A2%D0%B5%D1%81%D1%82+%D1%91" << QString::fromUtf8("Тест ё");
    QTest::newRow("magnet") << "magnet%3A%3Fxt%3Durn%3Abtih%3Aabc%26dn%3Dx" << "magnet:?xt=urn:btih:abc&dn=x";
}

void TestQueryParams::testDecoding()
{
    QFETCH(QString, raw);
    QFETCH(QString, expected);

    const QJsonObject params = parseQueryParams(QUrl("/api/torrent.import?path=" + raw + "&limit=5"));
    QCOMPARE(params.value("path").toString(), expected);
    QCOMPARE(params.value("limit").toInt(), 5);
    QCOMPARE(params.size(), 2);
}

void TestQueryParams::testDecodesNames()
{
    QCOMPARE(parseQueryParams(QUrl("/api/x?a%3Ab=1")).value("a:b").toInt(), 1);
}

void TestQueryParams::testCoercesTypes()
{
    const QJsonObject params = parseQueryParams(QUrl("/api/x?n=10&t=true&f=False&s=ubuntu&e="));
    QCOMPARE(params.value("n"), QJsonValue(10));
    QCOMPARE(params.value("t"), QJsonValue(true));
    QCOMPARE(params.value("f"), QJsonValue(false));
    QCOMPARE(params.value("s"), QJsonValue("ubuntu"));
    QCOMPARE(params.value("e"), QJsonValue(""));
}

void TestQueryParams::testEncodedJson()
{
    const QJsonObject expected { { "min", 1 }, { "max", 20 } };
    QCOMPARE(
        parseQueryParams(QUrl("/api/x?size=%7B%22min%22%3A1%2C%22max%22%3A20%7D")).value("size").toObject(), expected);
    QCOMPARE(parseQueryParams(QUrl("/api/x?size={\"min\":1,\"max\":20}")).value("size").toObject(), expected);
    QCOMPARE(
        parseQueryParams(QUrl("/api/x?hashes=[\"a\",\"b\"]")).value("hashes").toArray(), (QJsonArray { "a", "b" }));
}

void TestQueryParams::testNoQuery()
{
    QVERIFY(parseQueryParams(QUrl("/api/stats.get")).isEmpty());
    QVERIFY(parseQueryParams(QUrl("/api/stats.get?")).isEmpty());
}

QTEST_GUILESS_MAIN(TestQueryParams)
#include "test_query_params.moc"
