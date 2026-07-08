#include "service/BackupManager.h"

#include "core/BackupEngine.h"

#include <QThread>

namespace backup {
namespace {

void clearPassword(QByteArray *password)
{
    if (password == nullptr || password->isEmpty()) {
        return;
    }
    password->fill('\0');
    password->clear();
}

} // namespace

BackupManager::BackupManager(QObject *parent)
    : QObject(parent)
{
}

BackupManager::~BackupManager()
{
    if (workerThread_ != nullptr) {
        workerThread_->wait();
    }
}

bool BackupManager::isRunning() const
{
    return workerThread_ != nullptr;
}

void BackupManager::startBackup(const BackupConfig &config)
{
    startTask(Operation::Backup, config, RestoreConfig{});
}

void BackupManager::startRestore(const RestoreConfig &config)
{
    startTask(Operation::Restore, BackupConfig{}, config);
}

void BackupManager::startTask(Operation operation,
                              const BackupConfig &backupConfig,
                              const RestoreConfig &restoreConfig)
{
    if (workerThread_ != nullptr) {
        emit logMessage(QStringLiteral("当前已有任务在运行。"));
        return;
    }

    workerThread_ = QThread::create([this,
                                      operation,
                                      backupConfigCopy = backupConfig,
                                      restoreConfigCopy = restoreConfig]() mutable {
        BackupEngine engine;
        int lastProgress = -1;
        engine.setProgressCallback([this, &lastProgress](int percent) {
            if (percent == lastProgress) {
                return;
            }
            lastProgress = percent;
            emit progressChanged(percent);
        });
        engine.setLogCallback([this](const QString &message) {
            emit logMessage(message);
        });

        const OperationResult result = operation == Operation::Backup
                                           ? engine.backupDirectory(backupConfigCopy)
                                           : engine.restoreDirectory(restoreConfigCopy);
        clearPassword(&backupConfigCopy.encryptionPassword);
        clearPassword(&restoreConfigCopy.encryptionPassword);
        if (!result.outputPath.isEmpty()) {
            emit logMessage(QStringLiteral("输出位置：%1").arg(result.outputPath));
        }
        emit taskFinished(result.success, result.message);
    });

    connect(workerThread_, &QThread::finished,
            workerThread_, &QObject::deleteLater);
    connect(workerThread_, &QThread::finished,
            this, [this]() {
                workerThread_ = nullptr;
                emit runningChanged(false);
            });

    emit runningChanged(true);
    workerThread_->start();
}

} // namespace backup
