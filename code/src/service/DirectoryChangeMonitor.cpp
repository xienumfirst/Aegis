#include "service/DirectoryChangeMonitor.h"

#include <QDir>
#include <QFileInfo>
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>

#include <array>
#include <cstddef>
#endif

namespace backup {

DirectoryChangeMonitor::DirectoryChangeMonitor(QObject *parent)
    : QObject(parent)
{
}

DirectoryChangeMonitor::~DirectoryChangeMonitor()
{
    stop();
}

bool DirectoryChangeMonitor::start(const QString &rootPath, QString *errorMessage)
{
    stop();
    const QFileInfo rootInfo(rootPath);
    if (!rootInfo.isDir()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("监听路径不是有效目录：%1").arg(rootPath);
        }
        return false;
    }
    rootPath_ = rootInfo.absoluteFilePath();

#ifdef Q_OS_WIN
    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法创建目录监听停止事件。");
        }
        return false;
    }
    stopEvent_ = reinterpret_cast<quintptr>(stopEvent);
    workerThread_ = QThread::create([this, path = rootPath_, stopEvent]() {
        const std::wstring nativePath = QDir::toNativeSeparators(path).toStdWString();
        HANDLE directoryHandle = CreateFileW(
            nativePath.c_str(),
            FILE_LIST_DIRECTORY,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
            nullptr);
        if (directoryHandle == INVALID_HANDLE_VALUE) {
            emit monitoringError(QStringLiteral("无法打开实时监听目录：%1").arg(path));
            return;
        }

        HANDLE changeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (changeEvent == nullptr) {
            CloseHandle(directoryHandle);
            emit monitoringError(QStringLiteral("无法创建目录变化通知事件：%1").arg(path));
            return;
        }

        alignas(DWORD) std::array<std::byte, 64 * 1024> buffer{};
        const DWORD notifyFilter = FILE_NOTIFY_CHANGE_FILE_NAME
                                   | FILE_NOTIFY_CHANGE_DIR_NAME
                                   | FILE_NOTIFY_CHANGE_ATTRIBUTES
                                   | FILE_NOTIFY_CHANGE_SIZE
                                   | FILE_NOTIFY_CHANGE_LAST_WRITE;
        while (WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
            ResetEvent(changeEvent);
            OVERLAPPED overlapped{};
            overlapped.hEvent = changeEvent;
            const BOOL readStarted = ReadDirectoryChangesW(
                directoryHandle,
                buffer.data(),
                static_cast<DWORD>(buffer.size()),
                TRUE,
                notifyFilter,
                nullptr,
                &overlapped,
                nullptr);
            if (!readStarted) {
                if (WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
                    emit monitoringError(QStringLiteral("启动目录变化监听失败：%1").arg(path));
                }
                break;
            }

            HANDLE events[] = {stopEvent, changeEvent};
            const DWORD waitResult = WaitForMultipleObjects(2, events, FALSE, INFINITE);
            if (waitResult == WAIT_OBJECT_0) {
                CancelIoEx(directoryHandle, &overlapped);
                break;
            }
            if (waitResult != WAIT_OBJECT_0 + 1) {
                CancelIoEx(directoryHandle, &overlapped);
                emit monitoringError(QStringLiteral("等待目录变化通知失败：%1").arg(path));
                break;
            }

            DWORD transferredBytes = 0;
            if (!GetOverlappedResult(directoryHandle, &overlapped, &transferredBytes, FALSE)) {
                const DWORD error = GetLastError();
                if (error != ERROR_OPERATION_ABORTED
                    && WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
                    emit monitoringError(QStringLiteral("读取目录变化通知失败：%1").arg(path));
                }
                break;
            }
            emit sourceChanged();
        }

        CloseHandle(changeEvent);
        CloseHandle(directoryHandle);
    });
    workerThread_->start();
    return true;
#else
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("当前目录监听实现仅支持 Windows。");
    }
    return false;
#endif
}

void DirectoryChangeMonitor::stop()
{
#ifdef Q_OS_WIN
    if (stopEvent_ != 0) {
        SetEvent(reinterpret_cast<HANDLE>(stopEvent_));
    }
#endif
    if (workerThread_ != nullptr) {
        workerThread_->wait();
        delete workerThread_;
        workerThread_ = nullptr;
    }
#ifdef Q_OS_WIN
    if (stopEvent_ != 0) {
        CloseHandle(reinterpret_cast<HANDLE>(stopEvent_));
        stopEvent_ = 0;
    }
#endif
}

bool DirectoryChangeMonitor::isRunning() const
{
    return workerThread_ != nullptr && workerThread_->isRunning();
}

QString DirectoryChangeMonitor::rootPath() const
{
    return rootPath_;
}

} // namespace backup
