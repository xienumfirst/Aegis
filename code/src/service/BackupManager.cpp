#include "service/BackupManager.h"

#include "core/BackupEngine.h"
#include "service/BackupRetentionManager.h"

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

bool BackupManager::startBackup(const BackupConfig &config,
                                const QString &requestId,
                                const BackupExecutionOptions &options)
{
    return startTask(Operation::Backup, config, RestoreConfig{}, requestId, options);
}

bool BackupManager::startRestore(const RestoreConfig &config, const QString &requestId)
{
    return startTask(Operation::Restore, BackupConfig{}, config, requestId, {});
}

bool BackupManager::startTask(Operation operation,
                              const BackupConfig &backupConfig,
                              const RestoreConfig &restoreConfig,
                              const QString &requestId,
                              const BackupExecutionOptions &options)
{
    if (workerThread_ != nullptr) {
        emit logMessage(requestId, QStringLiteral("当前已有任务在运行。"));
        return false;
    }

    workerThread_ = QThread::create([this,
                                      operation,
                                      requestId,
                                      options,
                                      backupConfigCopy = backupConfig,
                                      restoreConfigCopy = restoreConfig]() mutable {
        BackupEngine engine;
        int lastProgress = -1;
        engine.setProgressCallback([this, requestId, &lastProgress](int percent) {
            if (percent == lastProgress) {
                return;
            }
            lastProgress = percent;
            emit progressChanged(requestId, percent);
        });
        engine.setLogCallback([this, requestId](const QString &message) {
            emit logMessage(requestId, message);
        });

        const OperationResult result = operation == Operation::Backup
                                           ? engine.backupDirectory(backupConfigCopy)
                                           : engine.restoreDirectory(restoreConfigCopy);
        clearPassword(&backupConfigCopy.encryptionPassword);
        clearPassword(&restoreConfigCopy.encryptionPassword);

        QString postProcessingWarning;
        if (result.success && operation == Operation::Backup && options.retentionEnabled()) {
            emit logMessage(requestId, QStringLiteral("正在清理超出保留数量的旧备份。"));
            if (!BackupRetentionManager::cleanup(options.retentionRoot,
                                                  options.maxRetainedVersions,
                                                  &postProcessingWarning)) {
                emit logMessage(requestId, postProcessingWarning);
            }
        }
        if (!result.outputPath.isEmpty()) {
            emit logMessage(requestId, QStringLiteral("输出位置：%1").arg(result.outputPath));
        }
        emit taskFinished(requestId,
                          result.success,
                          result.message,
                          result.outputPath,
                          postProcessingWarning);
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
    return true;
}

} // namespace backup
