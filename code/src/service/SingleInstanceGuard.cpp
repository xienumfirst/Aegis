#include "service/SingleInstanceGuard.h"

#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QStandardPaths>

#include <utility>

namespace backup {

SingleInstanceGuard::SingleInstanceGuard(QString lockFilePath)
    : lockFilePath_(std::move(lockFilePath))
{
    if (lockFilePath_.isEmpty()) {
        const QString applicationDataDir =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        lockFilePath_ = QDir(applicationDataDir).filePath(QStringLiteral("Aegis.lock"));
    }
}

SingleInstanceGuard::~SingleInstanceGuard() = default;

SingleInstanceGuard::AcquireResult SingleInstanceGuard::tryAcquire(QString *errorMessage)
{
    if (lockFile_ != nullptr && lockFile_->isLocked()) {
        return AcquireResult::Acquired;
    }

    const QFileInfo lockInfo(lockFilePath_);
    if (!QDir().mkpath(lockInfo.absolutePath())) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法创建单实例锁目录：%1").arg(lockInfo.absolutePath());
        }
        return AcquireResult::Error;
    }

    lockFile_ = std::make_unique<QLockFile>(lockFilePath_);
    lockFile_->setStaleLockTime(0);
    if (lockFile_->tryLock(0)) {
        return AcquireResult::Acquired;
    }
    if (lockFile_->error() == QLockFile::LockFailedError) {
        return AcquireResult::AlreadyRunning;
    }
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("无法创建程序实例锁：%1").arg(lockFilePath_);
    }
    return AcquireResult::Error;
}

QString SingleInstanceGuard::lockFilePath() const
{
    return lockFilePath_;
}

} // namespace backup
