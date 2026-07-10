#pragma once

#include <QObject>
#include <QString>

class QThread;

namespace backup {

class DirectoryChangeMonitor : public QObject
{
    Q_OBJECT

public:
    explicit DirectoryChangeMonitor(QObject *parent = nullptr);
    ~DirectoryChangeMonitor() override;

    bool start(const QString &rootPath, QString *errorMessage = nullptr);
    void stop();
    bool isRunning() const;
    QString rootPath() const;

signals:
    void sourceChanged();
    void monitoringError(const QString &message);

private:
    QString rootPath_;
    QThread *workerThread_ = nullptr;
    quintptr stopEvent_ = 0;
};

} // namespace backup
