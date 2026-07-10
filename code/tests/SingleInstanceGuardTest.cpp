#include <QtTest>

#include "service/SingleInstanceGuard.h"

#include <QTemporaryDir>

class SingleInstanceGuardTest : public QObject
{
    Q_OBJECT

private slots:
    void preventsASecondOwnerAndReleasesOnDestruction();
};

void SingleInstanceGuardTest::preventsASecondOwnerAndReleasesOnDestruction()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString lockPath = temporaryDir.filePath(QStringLiteral("instance.lock"));

    {
        backup::SingleInstanceGuard first(lockPath);
        backup::SingleInstanceGuard second(lockPath);
        QCOMPARE(first.tryAcquire(), backup::SingleInstanceGuard::AcquireResult::Acquired);
        QCOMPARE(second.tryAcquire(), backup::SingleInstanceGuard::AcquireResult::AlreadyRunning);
    }

    backup::SingleInstanceGuard third(lockPath);
    QCOMPARE(third.tryAcquire(), backup::SingleInstanceGuard::AcquireResult::Acquired);
}

QTEST_MAIN(SingleInstanceGuardTest)
#include "SingleInstanceGuardTest.moc"
