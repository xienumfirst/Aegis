#pragma once

#include <QMainWindow>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTextEdit;
class QWidget;
class PipelineIndicator;

namespace backup {
class BackupManager;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void selectBackupSourceFile();
    void selectBackupSourceDir();
    void selectBackupTargetDir();
    void selectBackupSetDir();
    void selectBackupPackageFile();
    void selectRestoreTargetDir();
    void startBackup();
    void startRestore();
    void handleTaskFinished(bool success, const QString &message);

private:
    enum class ActiveTask {
        None,
        Backup,
        Restore
    };

    QWidget *createBackupPage();
    QWidget *createRestorePage();
    QWidget *createLogPage();
    QWidget *createSidebar();
    QWidget *createHeader();
    void setBusy(bool busy);
    void appendLog(const QString &message);
    void switchPage(int index);
    void updateNavigation(int index);
    void handleProgressChanged(int percent);
    void updateDisplayedProgress();
    void updatePipelineFromLog(const QString &message);
    void updateStatusPill(ActiveTask task, bool success);

    backup::BackupManager *backupManager_ = nullptr;
    QStackedWidget *stackedWidget_ = nullptr;
    QPushButton *backupNavButton_ = nullptr;
    QPushButton *restoreNavButton_ = nullptr;
    QPushButton *logNavButton_ = nullptr;
    QPushButton *primaryActionButton_ = nullptr;
    QLabel *statusPillLabel_ = nullptr;
    QLabel *progressPercentLabel_ = nullptr;
    QLineEdit *backupSourceEdit_ = nullptr;
    QLineEdit *backupTargetEdit_ = nullptr;
    QComboBox *backupOutputModeComboBox_ = nullptr;
    QComboBox *compressionAlgorithmComboBox_ = nullptr;
    QComboBox *encryptionAlgorithmComboBox_ = nullptr;
    QLineEdit *extensionFilterEdit_ = nullptr;
    QLineEdit *nameFilterEdit_ = nullptr;
    QSpinBox *minSizeSpinBox_ = nullptr;
    QSpinBox *maxSizeSpinBox_ = nullptr;
    QLineEdit *backupSetEdit_ = nullptr;
    QLineEdit *restoreTargetEdit_ = nullptr;
    QCheckBox *overwriteCheckBox_ = nullptr;
    QTextEdit *logText_ = nullptr;
    QProgressBar *progressBar_ = nullptr;
    PipelineIndicator *backupPipeline_ = nullptr;
    PipelineIndicator *restorePipeline_ = nullptr;
    ActiveTask activeTask_ = ActiveTask::None;
    ActiveTask lastTask_ = ActiveTask::None;
    int backupProgress_ = 0;
    int restoreProgress_ = 0;
};
