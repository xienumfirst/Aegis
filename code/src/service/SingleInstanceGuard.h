#pragma once

#include <QString>

#include <memory>

class QLockFile;

namespace backup {

class SingleInstanceGuard
{
public:
    enum class AcquireResult
    {
        Acquired,
        AlreadyRunning,
        Error
    };

    explicit SingleInstanceGuard(QString lockFilePath = {});
    ~SingleInstanceGuard();

    AcquireResult tryAcquire(QString *errorMessage = nullptr);
    QString lockFilePath() const;

private:
    QString lockFilePath_;
    std::unique_ptr<QLockFile> lockFile_;
};

} // namespace backup
