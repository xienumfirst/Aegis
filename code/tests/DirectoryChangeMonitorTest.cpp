#include <QtTest>

#include "service/DirectoryChangeMonitor.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>

class DirectoryChangeMonitorTest : public QObject
{
    Q_OBJECT

private slots:
    void detectsChangesInALargeDirectoryTree();
};

void DirectoryChangeMonitorTest::detectsChangesInALargeDirectoryTree()
{
#ifndef Q_OS_WIN
    QSKIP("The native recursive monitor is Windows-specific.");
#else
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    for (int directoryIndex = 0; directoryIndex < 20; ++directoryIndex) {
        const QString directoryPath = temporaryDir.filePath(
            QStringLiteral("dir_%1").arg(directoryIndex));
        QVERIFY(QDir().mkpath(directoryPath));
        for (int fileIndex = 0; fileIndex < 100; ++fileIndex) {
            QFile file(QDir(directoryPath).filePath(
                QStringLiteral("file_%1.txt").arg(fileIndex)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("seed"), qint64(4));
        }
    }

    backup::DirectoryChangeMonitor monitor;
    QSignalSpy changedSpy(&monitor, &backup::DirectoryChangeMonitor::sourceChanged);
    QString errorMessage;
    QVERIFY2(monitor.start(temporaryDir.path(), &errorMessage), qPrintable(errorMessage));
    QTest::qWait(100);

    QFile changedFile(temporaryDir.filePath(QStringLiteral("dir_19/file_99.txt")));
    QVERIFY(changedFile.open(QIODevice::Append));
    QCOMPARE(changedFile.write("changed"), qint64(7));
    changedFile.close();
    QTRY_VERIFY_WITH_TIMEOUT(changedSpy.count() > 0, 5000);

    changedSpy.clear();
    QFile newFile(temporaryDir.filePath(QStringLiteral("new-file.txt")));
    QVERIFY(newFile.open(QIODevice::WriteOnly));
    newFile.write("new");
    newFile.close();
    QTRY_VERIFY_WITH_TIMEOUT(changedSpy.count() > 0, 5000);
    monitor.stop();
#endif
}

QTEST_MAIN(DirectoryChangeMonitorTest)
#include "DirectoryChangeMonitorTest.moc"
