#include "gui/AutomationPage.h"

#include "core/AutomationTypes.h"
#include "core/CompressionStrategy.h"
#include "gui/FileDialogHelper.h"
#include "service/AutomaticBackupService.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>

namespace {

class TaskToggleSwitch final : public QAbstractButton
{
public:
    explicit TaskToggleSwitch(QWidget *parent = nullptr)
        : QAbstractButton(parent)
    {
        setObjectName(QStringLiteral("TaskToggle"));
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(40, 24);
        setAccessibleName(QStringLiteral("启用任务"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        QColor trackColor = isChecked() ? QColor(QStringLiteral("#3FCDB0"))
                                        : QColor(QStringLiteral("#2A3542"));
        if (underMouse()) {
            trackColor = isChecked() ? QColor(QStringLiteral("#56D8BE"))
                                     : QColor(QStringLiteral("#3A4756"));
        }
        if (!isEnabled()) {
            trackColor.setAlpha(110);
        }

        const QRectF trackRect(0.5, 1.5, width() - 1.0, height() - 3.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(trackColor);
        painter.drawRoundedRect(trackRect, trackRect.height() / 2.0,
                                trackRect.height() / 2.0);

        const qreal knobSize = 16.0;
        const qreal knobX = isChecked() ? width() - knobSize - 4.0 : 4.0;
        const QRectF knobRect(knobX, (height() - knobSize) / 2.0, knobSize, knobSize);
        painter.setBrush(isChecked() ? QColor(QStringLiteral("#04342C"))
                                     : QColor(QStringLiteral("#8C99A8")));
        painter.drawEllipse(knobRect);
    }
};

QPushButton *createButton(const QString &text, QWidget *parent, bool primary = false)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(primary ? QStringLiteral("AutomationPrimaryButton")
                                  : QStringLiteral("SecondaryButton"));
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

QWidget *createPathEditor(QLineEdit **edit,
                          const QString &placeholder,
                          QWidget *parent,
                          const std::function<void()> &browseAction)
{
    auto *holder = new QWidget(parent);
    auto *layout = new QHBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    *edit = new QLineEdit(holder);
    (*edit)->setPlaceholderText(placeholder);
    auto *button = createButton(QStringLiteral("浏览"), holder);
    layout->addWidget(*edit, 1);
    layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, holder, browseAction);
    return holder;
}

void populateOutputModes(QComboBox *comboBox)
{
    comboBox->addItem(QStringLiteral("目录备份"),
                      static_cast<int>(backup::BackupConfig::OutputMode::Directory));
    comboBox->addItem(QStringLiteral("打包备份（.qbak）"),
                      static_cast<int>(backup::BackupConfig::OutputMode::Package));
    comboBox->addItem(QStringLiteral("压缩备份（.qbakz）"),
                      static_cast<int>(backup::BackupConfig::OutputMode::CompressedPackage));
}

void populateCompressionAlgorithms(QComboBox *comboBox)
{
    for (backup::CompressionAlgorithm algorithm :
         backup::CompressionStrategyFactory::supportedAlgorithms()) {
        comboBox->addItem(backup::CompressionStrategyFactory::displayName(algorithm),
                          static_cast<int>(algorithm));
    }
}

int comboIndexForData(const QComboBox *comboBox, int value)
{
    const int index = comboBox->findData(value);
    return index >= 0 ? index : 0;
}

QString displayDateTime(const QDateTime &dateTime)
{
    return dateTime.isValid()
               ? dateTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
               : QStringLiteral("--");
}

QString scheduledSummary(const backup::ScheduledBackupTask &task)
{
    QString recurrence;
    switch (task.scheduleType) {
    case backup::ScheduleType::Interval:
        recurrence = QStringLiteral("每 %1 分钟").arg(task.intervalMinutes);
        break;
    case backup::ScheduleType::Daily:
        recurrence = QStringLiteral("每天 %1").arg(task.executionTime.toString(QStringLiteral("HH:mm")));
        break;
    case backup::ScheduleType::Weekly:
        recurrence = QStringLiteral("每周 %1").arg(task.executionTime.toString(QStringLiteral("HH:mm")));
        break;
    }
    if (!task.enabled) {
        return recurrence + QStringLiteral(" · 已停用");
    }
    const QString nextRun = task.nextRun.isValid()
                                ? task.nextRun.toString(QStringLiteral("MM-dd HH:mm"))
                                : QStringLiteral("--");
    return recurrence + QStringLiteral(" · 下次 %1").arg(nextRun);
}

QString realtimeSummary(const backup::RealtimeBackupTask &task, const QString &status)
{
    if (!task.enabled) {
        return QStringLiteral("实时监听 · 已停用");
    }
    return QStringLiteral("实时监听 · %1")
        .arg(status.isEmpty() ? QStringLiteral("正在准备") : status);
}

QWidget *createTaskItemWidget(QListWidget *list,
                              QListWidgetItem *item,
                              const QString &title,
                              const QString &summary,
                              bool enabled)
{
    auto *card = new QWidget(list);
    card->setObjectName(QStringLiteral("AutomationTaskCard"));
    card->setProperty("taskId", item->data(Qt::UserRole));
    auto *layout = new QHBoxLayout(card);
    layout->setContentsMargins(14, 10, 14, 10);
    layout->setSpacing(10);

    auto *textLayout = new QVBoxLayout();
    textLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(4);
    auto *titleLabel = new QLabel(title, card);
    titleLabel->setObjectName(QStringLiteral("TaskItemTitle"));
    auto *summaryLabel = new QLabel(summary, card);
    summaryLabel->setObjectName(QStringLiteral("TaskItemSummary"));
    summaryLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    textLayout->addWidget(titleLabel);
    textLayout->addWidget(summaryLabel);

    auto *toggle = new TaskToggleSwitch(card);
    toggle->setChecked(enabled);
    toggle->setToolTip(enabled ? QStringLiteral("停用任务") : QStringLiteral("启用任务"));
    layout->addLayout(textLayout, 1);
    layout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
    return card;
}

void updateTaskItemWidget(QListWidget *list,
                          QListWidgetItem *item,
                          const QString &summary,
                          bool enabled,
                          const QString &status)
{
    QWidget *card = list->itemWidget(item);
    if (card == nullptr) {
        return;
    }
    if (QLabel *summaryLabel = card->findChild<QLabel *>(QStringLiteral("TaskItemSummary"))) {
        summaryLabel->setText(summary);
    }
    if (QAbstractButton *toggle = card->findChild<QAbstractButton *>(QStringLiteral("TaskToggle"))) {
        const QSignalBlocker blocker(toggle);
        toggle->setChecked(enabled);
        toggle->setToolTip(enabled ? QStringLiteral("停用任务") : QStringLiteral("启用任务"));
    }
    item->setToolTip(status);
    card->setToolTip(status);
}

} // namespace

AutomationPage::AutomationPage(backup::AutomaticBackupService *service, QWidget *parent)
    : QWidget(parent),
      service_(service)
{
    setObjectName(QStringLiteral("AutomationPage"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    tabWidget_ = new QTabWidget(this);
    tabWidget_->setObjectName(QStringLiteral("AutomationTabs"));
    tabWidget_->addTab(createScheduledTab(), QStringLiteral("定时备份"));
    tabWidget_->addTab(createRealtimeTab(), QStringLiteral("实时备份"));
    layout->addWidget(tabWidget_);

    if (service_ != nullptr) {
        connect(service_, &backup::AutomaticBackupService::tasksChanged,
                this, &AutomationPage::refreshTaskLists);
        connect(service_, &backup::AutomaticBackupService::jobStatusChanged,
                this, [this](const QString &taskId, const QString &) {
                    updateTaskMetadata(taskId);
                });
    }
    refreshTaskLists();
}

void AutomationPage::showScheduledTab()
{
    if (tabWidget_ != nullptr) {
        tabWidget_->setCurrentIndex(0);
    }
}

void AutomationPage::showRealtimeTab()
{
    if (tabWidget_ != nullptr) {
        tabWidget_->setCurrentIndex(1);
    }
}

void AutomationPage::updateTaskMetadata(const QString &taskId)
{
    if (service_ == nullptr) {
        return;
    }
    for (const backup::ScheduledBackupTask &task : service_->scheduledTasks()) {
        if (task.id != taskId) {
            continue;
        }
        if (editingScheduledId_ == taskId) {
            scheduledNextRunLabel_->setText(displayDateTime(task.nextRun));
            scheduledStatusLabel_->setText(service_->taskStatus(task.id));
        }
        for (int index = 0; index < scheduledList_->count(); ++index) {
            QListWidgetItem *item = scheduledList_->item(index);
            if (item->data(Qt::UserRole).toString() == taskId) {
                updateTaskItemWidget(scheduledList_,
                                     item,
                                     scheduledSummary(task),
                                     task.enabled,
                                     service_->taskStatus(task.id));
                break;
            }
        }
        return;
    }
    for (const backup::RealtimeBackupTask &task : service_->realtimeTasks()) {
        if (task.id != taskId) {
            continue;
        }
        if (editingRealtimeId_ == taskId) {
            realtimeLastRunLabel_->setText(displayDateTime(task.lastRun));
            realtimeStatusLabel_->setText(service_->taskStatus(task.id));
        }
        for (int index = 0; index < realtimeList_->count(); ++index) {
            QListWidgetItem *item = realtimeList_->item(index);
            if (item->data(Qt::UserRole).toString() == taskId) {
                updateTaskItemWidget(realtimeList_,
                                     item,
                                     realtimeSummary(task, service_->taskStatus(task.id)),
                                     task.enabled,
                                     service_->taskStatus(task.id));
                break;
            }
        }
        return;
    }
}

QWidget *AutomationPage::createScheduledTab()
{
    auto *tab = new QWidget(this);
    auto *layout = new QHBoxLayout(tab);
    layout->setContentsMargins(0, 14, 0, 0);
    layout->setSpacing(14);

    auto *listPanel = new QFrame(tab);
    listPanel->setObjectName(QStringLiteral("AutomationListPanel"));
    listPanel->setMinimumWidth(280);
    listPanel->setMaximumWidth(330);
    auto *listLayout = new QVBoxLayout(listPanel);
    listLayout->setContentsMargins(14, 14, 14, 14);
    listLayout->setSpacing(10);
    auto *listHeader = new QWidget(listPanel);
    auto *listHeaderLayout = new QHBoxLayout(listHeader);
    listHeaderLayout->setContentsMargins(0, 0, 0, 0);
    listHeaderLayout->setSpacing(8);
    auto *listTitle = new QLabel(QStringLiteral("定时任务"), listPanel);
    listTitle->setObjectName(QStringLiteral("CardTitle"));
    scheduledList_ = new QListWidget(listPanel);
    scheduledList_->setObjectName(QStringLiteral("AutomationTaskList"));
    auto *newButton = createButton(QStringLiteral("+ 新建"), listPanel);
    newButton->setObjectName(QStringLiteral("AutomationNewButton"));
    listHeaderLayout->addWidget(listTitle);
    listHeaderLayout->addStretch();
    listHeaderLayout->addWidget(newButton);
    listLayout->addWidget(listHeader);
    listLayout->addWidget(scheduledList_, 1);

    auto *editor = new QFrame(tab);
    editor->setObjectName(QStringLiteral("AutomationEditor"));
    auto *editorLayout = new QVBoxLayout(editor);
    editorLayout->setContentsMargins(18, 18, 18, 18);
    editorLayout->setSpacing(14);
    auto *form = new QFormLayout();
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(10);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    scheduledNameEdit_ = new QLineEdit(editor);
    scheduledNameEdit_->setPlaceholderText(QStringLiteral("任务名称"));
    scheduledEnabledCheckBox_ = new QCheckBox(QStringLiteral("启用任务"), editor);
    scheduledEnabledCheckBox_->hide();
    form->addRow(QStringLiteral("名称"), scheduledNameEdit_);
    form->addRow(QStringLiteral("备份源"),
                 createPathEditor(&scheduledSourceEdit_,
                                  QStringLiteral("选择需要定时备份的目录"),
                                  editor,
                                  [this]() {
                                      chooseDirectory(scheduledSourceEdit_, QStringLiteral("选择定时备份源"));
                                  }));
    form->addRow(QStringLiteral("保存到"),
                 createPathEditor(&scheduledTargetEdit_,
                                  QStringLiteral("选择自动备份保存目录"),
                                  editor,
                                  [this]() {
                                      chooseDirectory(scheduledTargetEdit_, QStringLiteral("选择自动备份保存目录"));
                                  }));

    auto *outputRow = new QWidget(editor);
    auto *outputLayout = new QHBoxLayout(outputRow);
    outputLayout->setContentsMargins(0, 0, 0, 0);
    outputLayout->setSpacing(10);
    scheduledOutputModeComboBox_ = new QComboBox(outputRow);
    scheduledCompressionComboBox_ = new QComboBox(outputRow);
    populateOutputModes(scheduledOutputModeComboBox_);
    populateCompressionAlgorithms(scheduledCompressionComboBox_);
    outputLayout->addWidget(scheduledOutputModeComboBox_, 1);
    outputLayout->addWidget(scheduledCompressionComboBox_, 1);
    form->addRow(QStringLiteral("输出"), outputRow);

    scheduleTypeComboBox_ = new QComboBox(editor);
    scheduleTypeComboBox_->addItem(QStringLiteral("按间隔"), static_cast<int>(backup::ScheduleType::Interval));
    scheduleTypeComboBox_->addItem(QStringLiteral("每天"), static_cast<int>(backup::ScheduleType::Daily));
    scheduleTypeComboBox_->addItem(QStringLiteral("每周"), static_cast<int>(backup::ScheduleType::Weekly));
    form->addRow(QStringLiteral("周期"), scheduleTypeComboBox_);

    intervalMinutesSpinBox_ = new QSpinBox(editor);
    intervalMinutesSpinBox_->setRange(1, 525600);
    intervalMinutesSpinBox_->setValue(60);
    intervalMinutesSpinBox_->setSuffix(QStringLiteral(" 分钟"));
    form->addRow(QStringLiteral("间隔"), intervalMinutesSpinBox_);

    executionTimeEdit_ = new QTimeEdit(QTime(2, 0), editor);
    executionTimeEdit_->setDisplayFormat(QStringLiteral("HH:mm"));
    form->addRow(QStringLiteral("执行时间"), executionTimeEdit_);

    auto *weekdayRow = new QWidget(editor);
    auto *weekdayLayout = new QHBoxLayout(weekdayRow);
    weekdayLayout->setContentsMargins(0, 0, 0, 0);
    weekdayLayout->setSpacing(8);
    const QStringList weekdayNames = {QStringLiteral("一"), QStringLiteral("二"),
                                      QStringLiteral("三"), QStringLiteral("四"),
                                      QStringLiteral("五"), QStringLiteral("六"),
                                      QStringLiteral("日")};
    for (std::size_t index = 0; index < weekdayCheckBoxes_.size(); ++index) {
        weekdayCheckBoxes_[index] = new QCheckBox(weekdayNames.at(static_cast<qsizetype>(index)), weekdayRow);
        weekdayLayout->addWidget(weekdayCheckBoxes_[index]);
    }
    weekdayLayout->addStretch();
    form->addRow(QStringLiteral("星期"), weekdayRow);

    scheduledRetentionSpinBox_ = new QSpinBox(editor);
    scheduledRetentionSpinBox_->setRange(1, 1000);
    scheduledRetentionSpinBox_->setValue(10);
    scheduledRetentionSpinBox_->setSuffix(QStringLiteral(" 个版本"));
    form->addRow(QStringLiteral("保留"), scheduledRetentionSpinBox_);

    scheduledNextRunLabel_ = new QLabel(QStringLiteral("--"), editor);
    scheduledNextRunLabel_->setObjectName(QStringLiteral("AutomationMeta"));
    scheduledStatusLabel_ = new QLabel(QStringLiteral("未保存"), editor);
    scheduledStatusLabel_->setObjectName(QStringLiteral("AutomationMeta"));
    scheduledStatusLabel_->setWordWrap(true);
    form->addRow(QStringLiteral("下次执行"), scheduledNextRunLabel_);
    form->addRow(QStringLiteral("最近状态"), scheduledStatusLabel_);
    editorLayout->addLayout(form);

    auto *actions = new QHBoxLayout();
    scheduledDeleteButton_ = createButton(QStringLiteral("删除任务"), editor);
    scheduledDeleteButton_->setObjectName(QStringLiteral("AutomationDangerButton"));
    scheduledRunButton_ = createButton(QStringLiteral("立即运行"), editor);
    auto *saveButton = createButton(QStringLiteral("保存任务"), editor, true);
    actions->addWidget(scheduledDeleteButton_);
    actions->addStretch();
    actions->addWidget(scheduledRunButton_);
    actions->addWidget(saveButton);
    editorLayout->addLayout(actions);
    editorLayout->addStretch();

    layout->addWidget(listPanel);
    layout->addWidget(editor, 1);

    connect(scheduledList_, &QListWidget::currentItemChanged,
            this, [this](QListWidgetItem *current) {
                if (current == nullptr) {
                    return;
                }
                selectScheduledTask(current->data(Qt::UserRole).toString());
            });
    connect(newButton, &QPushButton::clicked, this, &AutomationPage::resetScheduledEditor);
    connect(saveButton, &QPushButton::clicked, this, &AutomationPage::saveScheduledEditor);
    connect(scheduledDeleteButton_, &QPushButton::clicked,
            this, &AutomationPage::deleteScheduledTask);
    connect(scheduledRunButton_, &QPushButton::clicked,
            this, &AutomationPage::runScheduledTask);
    connect(scheduleTypeComboBox_, &QComboBox::currentIndexChanged,
            this, &AutomationPage::updateScheduledControls);
    connect(scheduledOutputModeComboBox_, &QComboBox::currentIndexChanged,
            this, &AutomationPage::updateScheduledControls);
    return tab;
}

QWidget *AutomationPage::createRealtimeTab()
{
    auto *tab = new QWidget(this);
    auto *layout = new QHBoxLayout(tab);
    layout->setContentsMargins(0, 14, 0, 0);
    layout->setSpacing(14);

    auto *listPanel = new QFrame(tab);
    listPanel->setObjectName(QStringLiteral("AutomationListPanel"));
    listPanel->setMinimumWidth(280);
    listPanel->setMaximumWidth(330);
    auto *listLayout = new QVBoxLayout(listPanel);
    listLayout->setContentsMargins(14, 14, 14, 14);
    listLayout->setSpacing(10);
    auto *listHeader = new QWidget(listPanel);
    auto *listHeaderLayout = new QHBoxLayout(listHeader);
    listHeaderLayout->setContentsMargins(0, 0, 0, 0);
    listHeaderLayout->setSpacing(8);
    auto *listTitle = new QLabel(QStringLiteral("实时任务"), listPanel);
    listTitle->setObjectName(QStringLiteral("CardTitle"));
    realtimeList_ = new QListWidget(listPanel);
    realtimeList_->setObjectName(QStringLiteral("AutomationTaskList"));
    auto *newButton = createButton(QStringLiteral("+ 新建"), listPanel);
    newButton->setObjectName(QStringLiteral("AutomationNewButton"));
    listHeaderLayout->addWidget(listTitle);
    listHeaderLayout->addStretch();
    listHeaderLayout->addWidget(newButton);
    listLayout->addWidget(listHeader);
    listLayout->addWidget(realtimeList_, 1);

    auto *editor = new QFrame(tab);
    editor->setObjectName(QStringLiteral("AutomationEditor"));
    auto *editorLayout = new QVBoxLayout(editor);
    editorLayout->setContentsMargins(18, 18, 18, 18);
    editorLayout->setSpacing(14);
    auto *form = new QFormLayout();
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(10);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    realtimeNameEdit_ = new QLineEdit(editor);
    realtimeNameEdit_->setPlaceholderText(QStringLiteral("任务名称"));
    realtimeEnabledCheckBox_ = new QCheckBox(QStringLiteral("启用监听"), editor);
    realtimeEnabledCheckBox_->hide();
    form->addRow(QStringLiteral("名称"), realtimeNameEdit_);
    form->addRow(QStringLiteral("监听目录"),
                 createPathEditor(&realtimeSourceEdit_,
                                  QStringLiteral("选择需要实时监听的目录"),
                                  editor,
                                  [this]() {
                                      chooseDirectory(realtimeSourceEdit_, QStringLiteral("选择实时备份源"));
                                  }));
    form->addRow(QStringLiteral("保存到"),
                 createPathEditor(&realtimeTargetEdit_,
                                  QStringLiteral("选择自动备份保存目录"),
                                  editor,
                                  [this]() {
                                      chooseDirectory(realtimeTargetEdit_, QStringLiteral("选择自动备份保存目录"));
                                  }));

    auto *outputRow = new QWidget(editor);
    auto *outputLayout = new QHBoxLayout(outputRow);
    outputLayout->setContentsMargins(0, 0, 0, 0);
    outputLayout->setSpacing(10);
    realtimeOutputModeComboBox_ = new QComboBox(outputRow);
    realtimeCompressionComboBox_ = new QComboBox(outputRow);
    populateOutputModes(realtimeOutputModeComboBox_);
    populateCompressionAlgorithms(realtimeCompressionComboBox_);
    outputLayout->addWidget(realtimeOutputModeComboBox_, 1);
    outputLayout->addWidget(realtimeCompressionComboBox_, 1);
    form->addRow(QStringLiteral("输出"), outputRow);

    debounceSecondsSpinBox_ = new QSpinBox(editor);
    debounceSecondsSpinBox_->setRange(1, 3600);
    debounceSecondsSpinBox_->setValue(3);
    debounceSecondsSpinBox_->setSuffix(QStringLiteral(" 秒"));
    cooldownSecondsSpinBox_ = new QSpinBox(editor);
    cooldownSecondsSpinBox_->setRange(0, 86400);
    cooldownSecondsSpinBox_->setValue(60);
    cooldownSecondsSpinBox_->setSuffix(QStringLiteral(" 秒"));
    realtimeRetentionSpinBox_ = new QSpinBox(editor);
    realtimeRetentionSpinBox_->setRange(1, 1000);
    realtimeRetentionSpinBox_->setValue(10);
    realtimeRetentionSpinBox_->setSuffix(QStringLiteral(" 个版本"));
    form->addRow(QStringLiteral("变化合并"), debounceSecondsSpinBox_);
    form->addRow(QStringLiteral("最短间隔"), cooldownSecondsSpinBox_);
    form->addRow(QStringLiteral("保留"), realtimeRetentionSpinBox_);

    realtimeLastRunLabel_ = new QLabel(QStringLiteral("--"), editor);
    realtimeLastRunLabel_->setObjectName(QStringLiteral("AutomationMeta"));
    realtimeStatusLabel_ = new QLabel(QStringLiteral("未保存"), editor);
    realtimeStatusLabel_->setObjectName(QStringLiteral("AutomationMeta"));
    realtimeStatusLabel_->setWordWrap(true);
    form->addRow(QStringLiteral("上次备份"), realtimeLastRunLabel_);
    form->addRow(QStringLiteral("监听状态"), realtimeStatusLabel_);
    editorLayout->addLayout(form);

    auto *actions = new QHBoxLayout();
    realtimeDeleteButton_ = createButton(QStringLiteral("删除任务"), editor);
    realtimeDeleteButton_->setObjectName(QStringLiteral("AutomationDangerButton"));
    realtimeRunButton_ = createButton(QStringLiteral("立即运行"), editor);
    auto *saveButton = createButton(QStringLiteral("保存任务"), editor, true);
    actions->addWidget(realtimeDeleteButton_);
    actions->addStretch();
    actions->addWidget(realtimeRunButton_);
    actions->addWidget(saveButton);
    editorLayout->addLayout(actions);
    editorLayout->addStretch();

    layout->addWidget(listPanel);
    layout->addWidget(editor, 1);

    connect(realtimeList_, &QListWidget::currentItemChanged,
            this, [this](QListWidgetItem *current) {
                if (current == nullptr) {
                    return;
                }
                selectRealtimeTask(current->data(Qt::UserRole).toString());
            });
    connect(newButton, &QPushButton::clicked, this, &AutomationPage::resetRealtimeEditor);
    connect(saveButton, &QPushButton::clicked, this, &AutomationPage::saveRealtimeEditor);
    connect(realtimeDeleteButton_, &QPushButton::clicked,
            this, &AutomationPage::deleteRealtimeTask);
    connect(realtimeRunButton_, &QPushButton::clicked,
            this, &AutomationPage::runRealtimeTask);
    connect(realtimeOutputModeComboBox_, &QComboBox::currentIndexChanged,
            this, &AutomationPage::updateRealtimeControls);
    return tab;
}

void AutomationPage::refreshTaskLists()
{
    if (service_ == nullptr || scheduledList_ == nullptr || realtimeList_ == nullptr) {
        return;
    }
    const QString scheduledSelection = editingScheduledId_;
    const QString realtimeSelection = editingRealtimeId_;

    {
        const QSignalBlocker blocker(scheduledList_);
        scheduledList_->clear();
        for (const backup::ScheduledBackupTask &task : service_->scheduledTasks()) {
            auto *item = new QListWidgetItem(scheduledList_);
            item->setData(Qt::UserRole, task.id);
            item->setToolTip(service_->taskStatus(task.id));
            item->setSizeHint(QSize(0, 76));
            QWidget *card = createTaskItemWidget(scheduledList_,
                                                 item,
                                                 task.name,
                                                 scheduledSummary(task),
                                                 task.enabled);
            card->setToolTip(service_->taskStatus(task.id));
            scheduledList_->setItemWidget(item, card);
            QAbstractButton *toggle = card->findChild<QAbstractButton *>(
                QStringLiteral("TaskToggle"));
            connect(toggle, &QAbstractButton::toggled,
                    this, [this, taskId = task.id, item](bool enabled) {
                        scheduledList_->setCurrentItem(item);
                        QTimer::singleShot(0, this, [this, taskId, enabled]() {
                            setScheduledTaskEnabled(taskId, enabled);
                        });
                    });
        }
    }
    {
        const QSignalBlocker blocker(realtimeList_);
        realtimeList_->clear();
        for (const backup::RealtimeBackupTask &task : service_->realtimeTasks()) {
            auto *item = new QListWidgetItem(realtimeList_);
            item->setData(Qt::UserRole, task.id);
            item->setToolTip(service_->taskStatus(task.id));
            item->setSizeHint(QSize(0, 76));
            QWidget *card = createTaskItemWidget(realtimeList_,
                                                 item,
                                                 task.name,
                                                 realtimeSummary(task, service_->taskStatus(task.id)),
                                                 task.enabled);
            card->setToolTip(service_->taskStatus(task.id));
            realtimeList_->setItemWidget(item, card);
            QAbstractButton *toggle = card->findChild<QAbstractButton *>(
                QStringLiteral("TaskToggle"));
            connect(toggle, &QAbstractButton::toggled,
                    this, [this, taskId = task.id, item](bool enabled) {
                        realtimeList_->setCurrentItem(item);
                        QTimer::singleShot(0, this, [this, taskId, enabled]() {
                            setRealtimeTaskEnabled(taskId, enabled);
                        });
                    });
        }
    }
    if (!scheduledSelection.isEmpty()) {
        selectScheduledTask(scheduledSelection);
    } else if (scheduledList_->count() > 0) {
        selectScheduledTask(scheduledList_->item(0)->data(Qt::UserRole).toString());
    }
    if (!realtimeSelection.isEmpty()) {
        selectRealtimeTask(realtimeSelection);
    } else if (realtimeList_->count() > 0) {
        selectRealtimeTask(realtimeList_->item(0)->data(Qt::UserRole).toString());
    }
}

void AutomationPage::selectScheduledTask(const QString &taskId)
{
    if (service_ == nullptr) {
        return;
    }
    for (const backup::ScheduledBackupTask &task : service_->scheduledTasks()) {
        if (task.id == taskId) {
            loadScheduledTask(task);
            for (int index = 0; index < scheduledList_->count(); ++index) {
                QListWidgetItem *item = scheduledList_->item(index);
                if (item->data(Qt::UserRole).toString() == taskId) {
                    const QSignalBlocker blocker(scheduledList_);
                    scheduledList_->setCurrentItem(item);
                    break;
                }
            }
            return;
        }
    }
}

void AutomationPage::selectRealtimeTask(const QString &taskId)
{
    if (service_ == nullptr) {
        return;
    }
    for (const backup::RealtimeBackupTask &task : service_->realtimeTasks()) {
        if (task.id == taskId) {
            loadRealtimeTask(task);
            for (int index = 0; index < realtimeList_->count(); ++index) {
                QListWidgetItem *item = realtimeList_->item(index);
                if (item->data(Qt::UserRole).toString() == taskId) {
                    const QSignalBlocker blocker(realtimeList_);
                    realtimeList_->setCurrentItem(item);
                    break;
                }
            }
            return;
        }
    }
}

void AutomationPage::loadScheduledTask(const backup::ScheduledBackupTask &task)
{
    editingScheduledId_ = task.id;
    scheduledNameEdit_->setText(task.name);
    scheduledEnabledCheckBox_->setChecked(task.enabled);
    scheduledSourceEdit_->setText(task.backupConfig.sourcePath);
    scheduledTargetEdit_->setText(task.backupConfig.targetRootDir);
    scheduledOutputModeComboBox_->setCurrentIndex(comboIndexForData(
        scheduledOutputModeComboBox_, static_cast<int>(task.backupConfig.outputMode)));
    scheduledCompressionComboBox_->setCurrentIndex(comboIndexForData(
        scheduledCompressionComboBox_, static_cast<int>(task.backupConfig.compressionAlgorithm)));
    scheduleTypeComboBox_->setCurrentIndex(comboIndexForData(
        scheduleTypeComboBox_, static_cast<int>(task.scheduleType)));
    intervalMinutesSpinBox_->setValue(task.intervalMinutes);
    executionTimeEdit_->setTime(task.executionTime);
    for (std::size_t index = 0; index < weekdayCheckBoxes_.size(); ++index) {
        weekdayCheckBoxes_[index]->setChecked(task.weekdays.contains(static_cast<int>(index) + 1));
    }
    scheduledRetentionSpinBox_->setValue(task.maxVersions);
    scheduledNextRunLabel_->setText(displayDateTime(task.nextRun));
    scheduledStatusLabel_->setText(service_->taskStatus(task.id));
    scheduledDeleteButton_->setEnabled(true);
    scheduledRunButton_->setEnabled(true);
    updateScheduledControls();
}

void AutomationPage::loadRealtimeTask(const backup::RealtimeBackupTask &task)
{
    editingRealtimeId_ = task.id;
    realtimeNameEdit_->setText(task.name);
    realtimeEnabledCheckBox_->setChecked(task.enabled);
    realtimeSourceEdit_->setText(task.backupConfig.sourcePath);
    realtimeTargetEdit_->setText(task.backupConfig.targetRootDir);
    realtimeOutputModeComboBox_->setCurrentIndex(comboIndexForData(
        realtimeOutputModeComboBox_, static_cast<int>(task.backupConfig.outputMode)));
    realtimeCompressionComboBox_->setCurrentIndex(comboIndexForData(
        realtimeCompressionComboBox_, static_cast<int>(task.backupConfig.compressionAlgorithm)));
    debounceSecondsSpinBox_->setValue(task.debounceSeconds);
    cooldownSecondsSpinBox_->setValue(task.cooldownSeconds);
    realtimeRetentionSpinBox_->setValue(task.maxVersions);
    realtimeLastRunLabel_->setText(displayDateTime(task.lastRun));
    realtimeStatusLabel_->setText(service_->taskStatus(task.id));
    realtimeDeleteButton_->setEnabled(true);
    realtimeRunButton_->setEnabled(true);
    updateRealtimeControls();
}

void AutomationPage::resetScheduledEditor()
{
    editingScheduledId_.clear();
    scheduledList_->clearSelection();
    scheduledNameEdit_->clear();
    scheduledEnabledCheckBox_->setChecked(true);
    scheduledSourceEdit_->clear();
    scheduledTargetEdit_->clear();
    scheduledOutputModeComboBox_->setCurrentIndex(0);
    scheduleTypeComboBox_->setCurrentIndex(comboIndexForData(
        scheduleTypeComboBox_, static_cast<int>(backup::ScheduleType::Daily)));
    intervalMinutesSpinBox_->setValue(60);
    executionTimeEdit_->setTime(QTime(2, 0));
    for (QCheckBox *checkBox : weekdayCheckBoxes_) {
        checkBox->setChecked(false);
    }
    weekdayCheckBoxes_.front()->setChecked(true);
    scheduledRetentionSpinBox_->setValue(10);
    scheduledNextRunLabel_->setText(QStringLiteral("保存后计算"));
    scheduledStatusLabel_->setText(QStringLiteral("未保存"));
    scheduledDeleteButton_->setEnabled(false);
    scheduledRunButton_->setEnabled(false);
    updateScheduledControls();
}

void AutomationPage::resetRealtimeEditor()
{
    editingRealtimeId_.clear();
    realtimeList_->clearSelection();
    realtimeNameEdit_->clear();
    realtimeEnabledCheckBox_->setChecked(true);
    realtimeSourceEdit_->clear();
    realtimeTargetEdit_->clear();
    realtimeOutputModeComboBox_->setCurrentIndex(0);
    debounceSecondsSpinBox_->setValue(3);
    cooldownSecondsSpinBox_->setValue(60);
    realtimeRetentionSpinBox_->setValue(10);
    realtimeLastRunLabel_->setText(QStringLiteral("--"));
    realtimeStatusLabel_->setText(QStringLiteral("未保存"));
    realtimeDeleteButton_->setEnabled(false);
    realtimeRunButton_->setEnabled(false);
    updateRealtimeControls();
}

void AutomationPage::saveScheduledEditor()
{
    backup::ScheduledBackupTask task;
    task.id = editingScheduledId_;
    task.name = scheduledNameEdit_->text().trimmed();
    task.enabled = scheduledEnabledCheckBox_->isChecked();
    task.backupConfig.sourcePath = scheduledSourceEdit_->text().trimmed();
    task.backupConfig.targetRootDir = scheduledTargetEdit_->text().trimmed();
    task.backupConfig.outputMode = static_cast<backup::BackupConfig::OutputMode>(
        scheduledOutputModeComboBox_->currentData().toInt());
    task.backupConfig.compressionAlgorithm = static_cast<backup::CompressionAlgorithm>(
        scheduledCompressionComboBox_->currentData().toInt());
    task.scheduleType = static_cast<backup::ScheduleType>(scheduleTypeComboBox_->currentData().toInt());
    task.intervalMinutes = intervalMinutesSpinBox_->value();
    task.executionTime = executionTimeEdit_->time();
    task.weekdays.clear();
    for (std::size_t index = 0; index < weekdayCheckBoxes_.size(); ++index) {
        if (weekdayCheckBoxes_[index]->isChecked()) {
            task.weekdays.append(static_cast<int>(index) + 1);
        }
    }
    task.maxVersions = scheduledRetentionSpinBox_->value();

    QString errorMessage;
    const QString taskId = service_->saveScheduledTask(task, &errorMessage);
    if (taskId.isEmpty()) {
        showError(errorMessage);
        return;
    }
    editingScheduledId_ = taskId;
    refreshTaskLists();
}

void AutomationPage::saveRealtimeEditor()
{
    backup::RealtimeBackupTask task;
    task.id = editingRealtimeId_;
    task.name = realtimeNameEdit_->text().trimmed();
    task.enabled = realtimeEnabledCheckBox_->isChecked();
    task.backupConfig.sourcePath = realtimeSourceEdit_->text().trimmed();
    task.backupConfig.targetRootDir = realtimeTargetEdit_->text().trimmed();
    task.backupConfig.outputMode = static_cast<backup::BackupConfig::OutputMode>(
        realtimeOutputModeComboBox_->currentData().toInt());
    task.backupConfig.compressionAlgorithm = static_cast<backup::CompressionAlgorithm>(
        realtimeCompressionComboBox_->currentData().toInt());
    task.debounceSeconds = debounceSecondsSpinBox_->value();
    task.cooldownSeconds = cooldownSecondsSpinBox_->value();
    task.maxVersions = realtimeRetentionSpinBox_->value();

    QString errorMessage;
    const QString taskId = service_->saveRealtimeTask(task, &errorMessage);
    if (taskId.isEmpty()) {
        showError(errorMessage);
        return;
    }
    editingRealtimeId_ = taskId;
    refreshTaskLists();
}

void AutomationPage::deleteScheduledTask()
{
    if (editingScheduledId_.isEmpty()) {
        return;
    }
    QString errorMessage;
    if (!service_->removeScheduledTask(editingScheduledId_, &errorMessage)) {
        showError(errorMessage);
        return;
    }
    resetScheduledEditor();
    refreshTaskLists();
}

void AutomationPage::deleteRealtimeTask()
{
    if (editingRealtimeId_.isEmpty()) {
        return;
    }
    QString errorMessage;
    if (!service_->removeRealtimeTask(editingRealtimeId_, &errorMessage)) {
        showError(errorMessage);
        return;
    }
    resetRealtimeEditor();
    refreshTaskLists();
}

void AutomationPage::setScheduledTaskEnabled(const QString &taskId, bool enabled)
{
    if (service_ == nullptr) {
        return;
    }
    for (backup::ScheduledBackupTask task : service_->scheduledTasks()) {
        if (task.id != taskId) {
            continue;
        }
        if (task.enabled == enabled) {
            return;
        }
        editingScheduledId_ = taskId;
        task.enabled = enabled;
        QString errorMessage;
        if (service_->saveScheduledTask(task, &errorMessage).isEmpty()) {
            showError(errorMessage);
            refreshTaskLists();
            return;
        }
        return;
    }
}

void AutomationPage::setRealtimeTaskEnabled(const QString &taskId, bool enabled)
{
    if (service_ == nullptr) {
        return;
    }
    for (backup::RealtimeBackupTask task : service_->realtimeTasks()) {
        if (task.id != taskId) {
            continue;
        }
        if (task.enabled == enabled) {
            return;
        }
        editingRealtimeId_ = taskId;
        task.enabled = enabled;
        QString errorMessage;
        if (service_->saveRealtimeTask(task, &errorMessage).isEmpty()) {
            showError(errorMessage);
            refreshTaskLists();
            return;
        }
        return;
    }
}

void AutomationPage::runScheduledTask()
{
    QString errorMessage;
    if (!service_->runScheduledNow(editingScheduledId_, &errorMessage)) {
        showError(errorMessage);
    }
}

void AutomationPage::runRealtimeTask()
{
    QString errorMessage;
    if (!service_->runRealtimeNow(editingRealtimeId_, &errorMessage)) {
        showError(errorMessage);
    }
}

void AutomationPage::updateScheduledControls()
{
    const auto scheduleType = static_cast<backup::ScheduleType>(
        scheduleTypeComboBox_->currentData().toInt());
    intervalMinutesSpinBox_->setEnabled(scheduleType == backup::ScheduleType::Interval);
    executionTimeEdit_->setEnabled(scheduleType != backup::ScheduleType::Interval);
    for (QCheckBox *checkBox : weekdayCheckBoxes_) {
        checkBox->setEnabled(scheduleType == backup::ScheduleType::Weekly);
    }
    const auto outputMode = static_cast<backup::BackupConfig::OutputMode>(
        scheduledOutputModeComboBox_->currentData().toInt());
    scheduledCompressionComboBox_->setEnabled(
        outputMode == backup::BackupConfig::OutputMode::CompressedPackage);
}

void AutomationPage::updateRealtimeControls()
{
    const auto outputMode = static_cast<backup::BackupConfig::OutputMode>(
        realtimeOutputModeComboBox_->currentData().toInt());
    realtimeCompressionComboBox_->setEnabled(
        outputMode == backup::BackupConfig::OutputMode::CompressedPackage);
}

void AutomationPage::chooseDirectory(QLineEdit *targetEdit, const QString &title)
{
    const QString directory = backup::gui::selectExistingDirectory(this, title);
    if (!directory.isEmpty()) {
        targetEdit->setText(directory);
    }
}

void AutomationPage::showError(const QString &message)
{
    QMessageBox messageBox(QMessageBox::Warning,
                           QStringLiteral("自动备份"),
                           message,
                           QMessageBox::Ok,
                           this);
    messageBox.setObjectName(QStringLiteral("ThemedMessageBox"));
    if (QPushButton *button = qobject_cast<QPushButton *>(messageBox.button(QMessageBox::Ok))) {
        button->setObjectName(QStringLiteral("DialogPrimaryButton"));
    }
    messageBox.exec();
}
