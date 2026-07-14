#pragma once

#include <QWidget>

#include <array>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTimeEdit;
class QTabWidget;

namespace backup {
class AutomaticBackupService;
struct ScheduledBackupTask;
struct RealtimeBackupTask;
}

class AutomationPage : public QWidget
{
    Q_OBJECT

public:
    explicit AutomationPage(backup::AutomaticBackupService *service,
                            QWidget *parent = nullptr);
    void showScheduledTab();
    void showRealtimeTab();

private:
    QWidget *createScheduledTab();
    QWidget *createRealtimeTab();
    void refreshTaskLists();
    void updateTaskMetadata(const QString &taskId);
    void selectScheduledTask(const QString &taskId);
    void selectRealtimeTask(const QString &taskId);
    void loadScheduledTask(const backup::ScheduledBackupTask &task);
    void loadRealtimeTask(const backup::RealtimeBackupTask &task);
    void resetScheduledEditor();
    void resetRealtimeEditor();
    void saveScheduledEditor();
    void saveRealtimeEditor();
    void deleteScheduledTask();
    void deleteRealtimeTask();
    void setScheduledTaskEnabled(const QString &taskId, bool enabled);
    void setRealtimeTaskEnabled(const QString &taskId, bool enabled);
    void runScheduledTask();
    void runRealtimeTask();
    void updateScheduledControls();
    void updateRealtimeControls();
    void showEmailSettingsDialog();
    void chooseDirectory(QLineEdit *targetEdit, const QString &title);
    void showSuccess(const QString &message);
    bool confirmTaskDeletion(const QString &taskType, const QString &taskName);
    void showError(const QString &message);

    backup::AutomaticBackupService *service_ = nullptr;
    QTabWidget *tabWidget_ = nullptr;

    QListWidget *scheduledList_ = nullptr;
    QLineEdit *scheduledNameEdit_ = nullptr;
    QCheckBox *scheduledEnabledCheckBox_ = nullptr;
    QLineEdit *scheduledSourceEdit_ = nullptr;
    QLineEdit *scheduledTargetEdit_ = nullptr;
    QComboBox *scheduledOutputModeComboBox_ = nullptr;
    QComboBox *scheduledCompressionComboBox_ = nullptr;
    QComboBox *scheduleTypeComboBox_ = nullptr;
    QSpinBox *intervalMinutesSpinBox_ = nullptr;
    QTimeEdit *executionTimeEdit_ = nullptr;
    std::array<QCheckBox *, 7> weekdayCheckBoxes_{};
    QSpinBox *scheduledRetentionSpinBox_ = nullptr;
    QCheckBox *scheduledEmailEnabledCheckBox_ = nullptr;
    QLineEdit *scheduledEmailRecipientEdit_ = nullptr;
    QCheckBox *scheduledNotifySuccessCheckBox_ = nullptr;
    QCheckBox *scheduledNotifyFailureCheckBox_ = nullptr;
    QLabel *scheduledNextRunLabel_ = nullptr;
    QLabel *scheduledStatusLabel_ = nullptr;
    QPushButton *scheduledDeleteButton_ = nullptr;
    QPushButton *scheduledRunButton_ = nullptr;
    QString editingScheduledId_;

    QListWidget *realtimeList_ = nullptr;
    QLineEdit *realtimeNameEdit_ = nullptr;
    QCheckBox *realtimeEnabledCheckBox_ = nullptr;
    QLineEdit *realtimeSourceEdit_ = nullptr;
    QLineEdit *realtimeTargetEdit_ = nullptr;
    QComboBox *realtimeOutputModeComboBox_ = nullptr;
    QComboBox *realtimeCompressionComboBox_ = nullptr;
    QSpinBox *debounceSecondsSpinBox_ = nullptr;
    QSpinBox *cooldownSecondsSpinBox_ = nullptr;
    QSpinBox *realtimeRetentionSpinBox_ = nullptr;
    QLabel *realtimeLastRunLabel_ = nullptr;
    QLabel *realtimeStatusLabel_ = nullptr;
    QPushButton *realtimeDeleteButton_ = nullptr;
    QPushButton *realtimeRunButton_ = nullptr;
    QString editingRealtimeId_;
};
