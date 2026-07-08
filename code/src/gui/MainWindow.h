#pragma once

#include <QMainWindow>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QProgressBar;
class QSpinBox;
class QTabWidget;
class QTextEdit;
class QWidget;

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
    QWidget *createBackupPage();
    QWidget *createRestorePage();
    QWidget *createLogPage();
    void setBusy(bool busy);
    void appendLog(const QString &message);

    backup::BackupManager *backupManager_ = nullptr;
    QTabWidget *tabWidget_ = nullptr;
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
};
