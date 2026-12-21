#include "common/logging.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <string>

using namespace rats::common;

// The log is process-wide, so every case opens a file of its own.
class TestLogging : public QObject {
    Q_OBJECT

private:
    QTemporaryDir dir_;

    QString logPath(const QString& name) const { return dir_.filePath(name + QStringLiteral("/rats-search.log")); }

    QString openIn(const QString& name)
    {
        QDir().mkpath(dir_.filePath(name));
        const QString path = logPath(name);
        return openLogFile(path.toStdString()) ? path : QString();
    }

    static QByteArray contents(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private slots:
    void init()
    {
        QVERIFY(dir_.isValid());
        applyLogSizeBudget(kDefaultLogMaxSizeMb);
        setLogLevel(LogLevel::Info);
    }

    // Torrent names and user directories are not ASCII: neither may be mangled.
    void utf8PathAndMessage()
    {
        const QString path = openIn(QString::fromUtf8("\xd0\x9b\xd0\xbe\xd0\xb3\xd0\xb8"));
        QVERIFY(!path.isEmpty());
        const QByteArray name("\xd0\xa0\xd0\xb0\xd0\xb7\xd0\xb4\xd0\xb0\xd1\x87\xd0\xb0");
        writeLog(LogLevel::Info, name.toStdString());
        QVERIFY(contents(path).contains(name));
    }

    void dropsRecordsBelowTheLevel()
    {
        const QString path = openIn("level");
        writeLog(LogLevel::Debug, "quiet-debug");
        setLogLevel(LogLevel::Debug);
        writeLog(LogLevel::Debug, "loud-debug");
        QVERIFY(!contents(path).contains("quiet-debug"));
        QVERIFY(contents(path).contains("loud-debug"));
    }

    void rotatesOnOpen()
    {
        const QString path = openIn("restart");
        writeLog(LogLevel::Info, "first-run");
        QVERIFY(!openIn("restart").isEmpty());
        writeLog(LogLevel::Info, "second-run");
        QVERIFY(contents(path + ".1").contains("first-run"));
        QVERIFY(!contents(path).contains("first-run"));
        QVERIFY(contents(path).contains("second-run"));
    }

    void reportsAFileItCannotOpen() { QVERIFY(!openLogFile(logPath("no-such-directory").toStdString())); }

    // Lowering the budget caps the file that is open, without a restart and
    // without losing or repeating what is in it.
    void budgetAppliesToTheOpenFile()
    {
        const QString path = openIn("budget");
        writeLog(LogLevel::Info, "before-change");
        applyLogSizeBudget(kMinLogMaxSizeMb);
        writeLog(LogLevel::Info, "after-change");
        QCOMPARE(contents(path).count("before-change"), 1);
        QCOMPARE(contents(path).count("after-change"), 1);
        QVERIFY(!QFile::exists(path + ".1"));

        const std::string line(64 * 1024, 'x');
        for (int written = 0; written < 2 * kMinLogMaxSizeMb * 1024 * 1024; written += int(line.size()))
            writeLog(LogLevel::Info, line);

        qint64 total = QFileInfo(path).size();
        for (int i = 1; i <= kLogRetentionCount; ++i)
            total += QFileInfo(path + "." + QString::number(i)).size();
        QVERIFY(QFile::exists(path + "." + QString::number(kLogRetentionCount)));
        QVERIFY(!QFile::exists(path + "." + QString::number(kLogRetentionCount + 1)));
        QVERIFY2(total <= qint64(kMinLogMaxSizeMb) * 1024 * 1024, qPrintable(QString::number(total)));
    }
};

QTEST_APPLESS_MAIN(TestLogging)
#include "test_logging.moc"
