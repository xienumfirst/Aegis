#include "gui/MainWindow.h"

#include "core/BackupTypes.h"
#include "core/CompressionStrategy.h"
#include "core/EncryptionStrategy.h"
#include "gui/AutomationPage.h"
#include "gui/FileDialogHelper.h"
#include "gui/PipelineIndicator.h"
#include "gui/Theme.h"
#include "service/AutomaticBackupService.h"
#include "service/BackupManager.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWidget>

namespace
{

    QPushButton *createCommandButton(const QString &text, QWidget *parent)
    {
        auto *button = new QPushButton(text, parent);
        button->setObjectName(QStringLiteral("SecondaryButton"));
        button->setMinimumSize(104, 44);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    }

    QLabel *createHintLabel(const QString &text, QWidget *parent)
    {
        auto *label = new QLabel(text, parent);
        label->setWordWrap(true);
        label->setObjectName(QStringLiteral("HintLabel"));
        return label;
    }

    QLabel *createFieldLabel(const QString &text, QWidget *parent)
    {
        auto *label = new QLabel(text, parent);
        label->setObjectName(QStringLiteral("FieldLabel"));
        return label;
    }

    void addCardHeader(QVBoxLayout *layout, QWidget *parent, const QString &iconText, const QString &title)
    {
        auto *headerLayout = new QHBoxLayout();
        headerLayout->setContentsMargins(0, 0, 0, 6);
        headerLayout->setSpacing(9);

        auto *iconLabel = new QLabel(iconText, parent);
        iconLabel->setObjectName(QStringLiteral("CardIcon"));
        iconLabel->setFixedWidth(18);
        iconLabel->setAlignment(Qt::AlignCenter);

        auto *titleLabel = new QLabel(title, parent);
        titleLabel->setObjectName(QStringLiteral("CardTitle"));

        headerLayout->addWidget(iconLabel);
        headerLayout->addWidget(titleLabel);
        headerLayout->addStretch();
        layout->addLayout(headerLayout);
    }

    QFrame *createCard(QWidget *parent, const QString &objectName, const QString &iconText, const QString &title)
    {
        auto *card = new QFrame(parent);
        card->setObjectName(objectName);
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(12);
        addCardHeader(layout, card, iconText, title);
        return card;
    }

    QWidget *createLabeledControl(const QString &labelText, QWidget *control, QWidget *parent)
    {
        auto *holder = new QWidget(parent);
        auto *layout = new QVBoxLayout(holder);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(7);
        layout->addWidget(createFieldLabel(labelText, holder));
        layout->addWidget(control);
        return holder;
    }

    QScrollArea *createPageScrollArea(QWidget *page, QWidget *parent)
    {
        auto *scrollArea = new QScrollArea(parent);
        scrollArea->setObjectName(QStringLiteral("PageScroll"));
        scrollArea->viewport()->setObjectName(QStringLiteral("PageViewport"));
        scrollArea->setWidgetResizable(true);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scrollArea->setAutoFillBackground(false);
        scrollArea->viewport()->setAutoFillBackground(false);
        page->setObjectName(QStringLiteral("PageCanvas"));
        page->setAutoFillBackground(false);
        page->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        scrollArea->setWidget(page);
        return scrollArea;
    }

    QStringList parseExtensionList(const QString &text)
    {
        QStringList extensions;
        const QStringList parts = text.split(QRegularExpression("[,;，；\\s]+"), Qt::SkipEmptyParts);
        for (QString extension : parts)
        {
            extension = extension.trimmed();
            if (!extension.isEmpty())
            {
                extensions.append(extension);
            }
        }
        return extensions;
    }

    qint64 kilobytesToBytes(int kilobytes)
    {
        return kilobytes > 0 ? static_cast<qint64>(kilobytes) * 1024 : -1;
    }

    void showThemedMessage(QWidget *parent,
                           QMessageBox::Icon icon,
                           const QString &title,
                           const QString &message)
    {
        QMessageBox messageBox(parent);
        messageBox.setObjectName(QStringLiteral("ThemedMessageBox"));
        messageBox.setIcon(icon);
        messageBox.setWindowTitle(title);
        messageBox.setText(message);
        messageBox.setTextInteractionFlags(Qt::TextSelectableByMouse);
        messageBox.setStandardButtons(QMessageBox::Ok);
        if (auto *okButton = qobject_cast<QPushButton *>(messageBox.button(QMessageBox::Ok)))
        {
            okButton->setObjectName(QStringLiteral("DialogPrimaryButton"));
        }
        messageBox.exec();
    }

    void clearPassword(QByteArray *password)
    {
        if (password == nullptr || password->isEmpty())
        {
            return;
        }
        password->fill('\0');
        password->clear();
    }

    QByteArray promptPassword(QWidget *parent, const QString &title, bool confirmPassword)
    {
        QDialog dialog(parent);
        dialog.setObjectName(QStringLiteral("PasswordDialog"));
        dialog.setWindowTitle(title);
        dialog.setModal(true);

        auto *layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(22, 20, 22, 18);
        layout->setSpacing(14);

        auto *gridLayout = new QGridLayout();
        gridLayout->setHorizontalSpacing(10);
        gridLayout->setVerticalSpacing(12);

        auto *passwordEdit = new QLineEdit(&dialog);
        passwordEdit->setEchoMode(QLineEdit::Password);
        passwordEdit->setMinimumWidth(320);
        QLineEdit *confirmEdit = nullptr;
        if (confirmPassword)
        {
            confirmEdit = new QLineEdit(&dialog);
            confirmEdit->setEchoMode(QLineEdit::Password);
        }
        auto *showPasswordCheckBox = new QCheckBox(QStringLiteral("显示密码"), &dialog);

        gridLayout->addWidget(createFieldLabel(QStringLiteral("密码："), &dialog), 0, 0);
        gridLayout->addWidget(passwordEdit, 0, 1);
        if (confirmPassword)
        {
            gridLayout->addWidget(createFieldLabel(QStringLiteral("确认密码："), &dialog), 1, 0);
            gridLayout->addWidget(confirmEdit, 1, 1);
        }
        gridLayout->addWidget(showPasswordCheckBox, confirmPassword ? 2 : 1, 1);

        auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        if (QPushButton *okButton = buttonBox->button(QDialogButtonBox::Ok))
        {
            okButton->setObjectName(QStringLiteral("DialogPrimaryButton"));
        }
        layout->addLayout(gridLayout);
        layout->addWidget(buttonBox);

        QObject::connect(showPasswordCheckBox, &QCheckBox::toggled,
                         &dialog, [passwordEdit, confirmEdit](bool checked)
                         {
                         const QLineEdit::EchoMode mode = checked ? QLineEdit::Normal
                                                                  : QLineEdit::Password;
                         passwordEdit->setEchoMode(mode);
                         if (confirmEdit != nullptr) {
                             confirmEdit->setEchoMode(mode);
                         } });
        QObject::connect(buttonBox, &QDialogButtonBox::rejected,
                         &dialog, &QDialog::reject);
        QObject::connect(buttonBox, &QDialogButtonBox::accepted,
                         &dialog, [&dialog, passwordEdit, confirmEdit, confirmPassword]()
                         {
                         if (passwordEdit->text().isEmpty()) {
                             showThemedMessage(&dialog,
                                               QMessageBox::Warning,
                                               QStringLiteral("提示"),
                                               QStringLiteral("密码不能为空。"));
                             return;
                         }
                         if (confirmPassword
                                 && confirmEdit != nullptr
                                 && passwordEdit->text() != confirmEdit->text()) {
                             showThemedMessage(&dialog,
                                               QMessageBox::Warning,
                                               QStringLiteral("提示"),
                                               QStringLiteral("两次输入的密码不一致。"));
                             return;
                         }
                         dialog.accept(); });

        if (dialog.exec() != QDialog::Accepted)
        {
            passwordEdit->clear();
            if (confirmEdit != nullptr)
            {
                confirmEdit->clear();
            }
            return {};
        }
        QByteArray password = passwordEdit->text().toUtf8();
        passwordEdit->clear();
        if (confirmEdit != nullptr)
        {
            confirmEdit->clear();
        }
        return password;
    }

    QString logColorForMessage(const QString &message)
    {
        if (message.contains(QStringLiteral("失败")) || message.contains(QStringLiteral("无法")) || message.contains(QStringLiteral("错误")) || message.contains(QStringLiteral("缺失")) || message.contains(QStringLiteral("损坏")))
        {
            return QString::fromLatin1(backup::gui::ThemeColors::StateError);
        }
        if (message.contains(QStringLiteral("完成")) || message.contains(QStringLiteral("已备份")) || message.contains(QStringLiteral("已还原")))
        {
            return QString::fromLatin1(backup::gui::ThemeColors::AccentTeal);
        }
        return QString::fromLatin1(backup::gui::ThemeColors::TextMuted);
    }

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      backupManager_(new backup::BackupManager(this)),
      automaticBackupService_(new backup::AutomaticBackupService(backupManager_, {}, this))
{
    auto *centralWidget = new QWidget(this);
    centralWidget->setObjectName(QStringLiteral("Root"));

    auto *rootLayout = new QHBoxLayout(centralWidget);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    rootLayout->addWidget(createSidebar());

    auto *contentWidget = new QWidget(centralWidget);
    contentWidget->setObjectName(QStringLiteral("MainContent"));
    auto *contentLayout = new QVBoxLayout(contentWidget);
    contentLayout->setContentsMargins(36, 24, 28, 18);
    contentLayout->setSpacing(14);

    contentLayout->addWidget(createHeader());

    stackedWidget_ = new QStackedWidget(contentWidget);
    stackedWidget_->addWidget(createPageScrollArea(createBackupPage(), stackedWidget_));
    stackedWidget_->addWidget(createPageScrollArea(createRestorePage(), stackedWidget_));
    stackedWidget_->addWidget(createPageScrollArea(createLogPage(), stackedWidget_));
    automationPage_ = new AutomationPage(automaticBackupService_, stackedWidget_);
    stackedWidget_->addWidget(createPageScrollArea(automationPage_, stackedWidget_));
    contentLayout->addWidget(stackedWidget_, 1);

    auto *progressLayout = new QHBoxLayout();
    progressLayout->setContentsMargins(0, 0, 0, 0);
    progressLayout->setSpacing(18);

    primaryActionButton_ = createCommandButton(QStringLiteral("开始备份"), contentWidget);
    primaryActionButton_->setObjectName(QStringLiteral("PrimaryButton"));

    progressBar_ = new QProgressBar(contentWidget);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setTextVisible(false);

    progressPercentLabel_ = new QLabel(QStringLiteral("0%"), contentWidget);
    progressPercentLabel_->setObjectName(QStringLiteral("ProgressPercent"));
    progressPercentLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    progressLayout->addWidget(primaryActionButton_, 0, Qt::AlignVCenter);
    progressLayout->addWidget(progressBar_, 1, Qt::AlignVCenter);
    progressLayout->addWidget(progressPercentLabel_, 0, Qt::AlignVCenter);
    contentLayout->addLayout(progressLayout);

    rootLayout->addWidget(contentWidget, 1);

    setCentralWidget(centralWidget);
    setWindowTitle(QStringLiteral("Aegis 数据备份系统"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/app-icon.svg")));
    QSize initialSize(1120, 720);
    if (const QScreen *screen = QGuiApplication::primaryScreen())
    {
        const QSize availableSize = screen->availableGeometry().size();
        initialSize.setWidth(qMin(initialSize.width(), qMax(760, availableSize.width() - 80)));
        initialSize.setHeight(qMin(initialSize.height(), qMax(520, availableSize.height() - 80)));
    }
    resize(initialSize);
    switchPage(0);

    connect(backupManager_, &backup::BackupManager::progressChanged,
            this, [this](const QString &requestId, int percent) {
                if (requestId.isEmpty()) {
                    handleProgressChanged(percent);
                }
            });
    connect(backupManager_, &backup::BackupManager::logMessage,
            this, [this](const QString &requestId, const QString &message) {
                appendLog(requestId.isEmpty()
                              ? message
                              : QStringLiteral("[自动任务] %1").arg(message));
            });
    connect(backupManager_, &backup::BackupManager::taskFinished,
            this, [this](const QString &requestId,
                         bool success,
                         const QString &message,
                         const QString &,
                         const QString &) {
                if (requestId.isEmpty()) {
                    handleTaskFinished(success, message);
                }
            });
    connect(backupManager_, &backup::BackupManager::runningChanged,
            this, &MainWindow::setBusy);
    connect(primaryActionButton_, &QPushButton::clicked,
            this, [this]()
            {
                if (stackedWidget_ == nullptr) {
                    return;
                }
                if (stackedWidget_->currentIndex() == 0) {
                    startBackup();
                } else if (stackedWidget_->currentIndex() == 1) {
                    startRestore();
                } });
    connect(automaticBackupService_, &backup::AutomaticBackupService::logMessage,
            this, &MainWindow::appendLog);
    connect(automaticBackupService_, &backup::AutomaticBackupService::jobProgressChanged,
            this, [this](const QString &, int percent) {
                automaticProgress_ = qBound(0, percent, 100);
                updateDisplayedProgress();
            });
    connect(automaticBackupService_, &backup::AutomaticBackupService::jobStatusChanged,
            this, [this](const QString &taskId, const QString &status) {
                if (status == QStringLiteral("正在备份")) {
                    automaticProgress_ = 0;
                }
                updateAutomaticStatus(taskId, status);
                updateDisplayedProgress();
            });

    setupSystemTray();
    automaticBackupService_->start();
}

MainWindow::~MainWindow()
{
    automaticBackupService_->stop();
}

QWidget *MainWindow::createSidebar()
{
    auto *sidebar = new QWidget(this);
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(116);

    auto *layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(14, 26, 14, 14);
    layout->setSpacing(10);

    auto createNavButton = [sidebar](const QString &text)
    {
        auto *button = new QPushButton(text, sidebar);
        button->setObjectName(QStringLiteral("NavButton"));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };

    backupNavButton_ = createNavButton(QStringLiteral("↑\n备份"));
    restoreNavButton_ = createNavButton(QStringLiteral("↓\n还原"));
    automationNavButton_ = createNavButton(QStringLiteral("◷\n自动"));
    logNavButton_ = createNavButton(QStringLiteral("☰\n日志"));

    layout->addWidget(backupNavButton_);
    layout->addWidget(restoreNavButton_);
    layout->addWidget(automationNavButton_);
    layout->addWidget(logNavButton_);
    layout->addStretch();

    connect(backupNavButton_, &QPushButton::clicked,
            this, [this]()
            { switchPage(0); });
    connect(restoreNavButton_, &QPushButton::clicked,
            this, [this]()
            { switchPage(1); });
    connect(logNavButton_, &QPushButton::clicked,
            this, [this]()
            { switchPage(2); });
    connect(automationNavButton_, &QPushButton::clicked,
            this, [this]()
            { switchPage(3); });

    return sidebar;
}

QWidget *MainWindow::createHeader()
{
    auto *header = new QFrame(this);
    header->setObjectName(QStringLiteral("Header"));
    auto *layout = new QHBoxLayout(header);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(18);

    auto *titleLayout = new QVBoxLayout();
    titleLayout->setContentsMargins(0, 0, 0, 0);
    titleLayout->setSpacing(4);

    auto *titleLabel = new QLabel(QStringLiteral("Aegis"), header);
    titleLabel->setObjectName(QStringLiteral("AppTitle"));
    auto *subtitleLabel = createHintLabel(
        QStringLiteral("面向课程实验的数据备份工具 · 可校验 · 可还原"),
        header);
    subtitleLabel->setObjectName(QStringLiteral("Subtitle"));

    titleLayout->addWidget(titleLabel);
    titleLayout->addWidget(subtitleLabel);

    statusPillLabel_ = new QLabel(
        QStringLiteral("<span style=\"color:%1;\">●</span> 等待首次任务")
            .arg(QString::fromLatin1(backup::gui::ThemeColors::TextMuted)),
        header);
    statusPillLabel_->setObjectName(QStringLiteral("StatusPill"));
    statusPillLabel_->setTextFormat(Qt::RichText);
    statusPillLabel_->setToolTip(
        QStringLiteral("当前显示最近一次手动任务状态；后续实时备份可复用此状态入口。"));

    layout->addLayout(titleLayout, 1);
    layout->addWidget(statusPillLabel_, 0, Qt::AlignTop);
    return header;
}

QWidget *MainWindow::createBackupPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *sourceCard = createCard(page, QStringLiteral("cardSource"), QStringLiteral("□"), QStringLiteral("备份源"));
    auto *sourceLayout = qobject_cast<QVBoxLayout *>(sourceCard->layout());

    auto *sourceRow = new QHBoxLayout();
    sourceRow->setSpacing(10);
    backupSourceEdit_ = new QLineEdit(sourceCard);
    backupSourceEdit_->setPlaceholderText(QStringLiteral("可选择单个文件，也可以选择整个文件夹"));

    auto *fileButton = createCommandButton(QStringLiteral("选文件"), sourceCard);
    auto *dirButton = createCommandButton(QStringLiteral("选文件夹"), sourceCard);

    sourceRow->addWidget(backupSourceEdit_, 1);
    sourceRow->addWidget(fileButton);
    sourceRow->addWidget(dirButton);
    sourceLayout->addLayout(sourceRow);
    sourceLayout->addWidget(
        createHintLabel(QStringLiteral("单文件备份会保留文件名；文件夹备份会保留目录树结构。"), sourceCard));

    auto *outputCard = createCard(page, QStringLiteral("cardOutput"), QStringLiteral("◇"), QStringLiteral("备份输出"));
    auto *outputLayout = qobject_cast<QVBoxLayout *>(outputCard->layout());

    backupTargetEdit_ = new QLineEdit(outputCard);
    backupTargetEdit_->setPlaceholderText(QStringLiteral("保存到：选择备份集的父目录"));
    backupOutputModeComboBox_ = new QComboBox(outputCard);
    backupOutputModeComboBox_->addItem(QStringLiteral("目录备份"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::Directory));
    backupOutputModeComboBox_->addItem(QStringLiteral("打包备份（.qbak）"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::Package));
    backupOutputModeComboBox_->addItem(QStringLiteral("压缩包备份（.qbakz）"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::CompressedPackage));
    backupOutputModeComboBox_->addItem(QStringLiteral("加密压缩包备份（.qbakze）"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::EncryptedCompressedPackage));

    compressionAlgorithmComboBox_ = new QComboBox(outputCard);
    for (backup::CompressionAlgorithm algorithm : backup::CompressionStrategyFactory::supportedAlgorithms())
    {
        compressionAlgorithmComboBox_->addItem(backup::CompressionStrategyFactory::displayName(algorithm),
                                               static_cast<int>(algorithm));
    }

    encryptionAlgorithmComboBox_ = new QComboBox(outputCard);
    encryptionAlgorithmComboBox_->setObjectName(QStringLiteral("EncryptionComboBox"));
    for (backup::EncryptionAlgorithm algorithm : backup::EncryptionStrategyFactory::supportedAlgorithms())
    {
        encryptionAlgorithmComboBox_->addItem(backup::EncryptionStrategyFactory::displayName(algorithm),
                                              static_cast<int>(algorithm));
    }

    auto *comboRow = new QHBoxLayout();
    comboRow->setSpacing(14);
    comboRow->addWidget(createLabeledControl(QStringLiteral("备份方式"), backupOutputModeComboBox_, outputCard), 1);
    comboRow->addWidget(createLabeledControl(QStringLiteral("压缩算法"), compressionAlgorithmComboBox_, outputCard), 1);
    comboRow->addWidget(createLabeledControl(QStringLiteral("加密算法"), encryptionAlgorithmComboBox_, outputCard), 1);
    outputLayout->addLayout(comboRow);

    auto *targetButton = createCommandButton(QStringLiteral("浏览"), outputCard);
    auto *targetRow = new QHBoxLayout();
    targetRow->setSpacing(10);
    targetRow->addWidget(backupTargetEdit_, 1);
    targetRow->addWidget(targetButton);
    outputLayout->addLayout(targetRow);
    outputLayout->addWidget(
        createHintLabel(QStringLiteral("目录备份生成 backup_时间戳 目录；打包、压缩和加密模式分别生成 .qbak、.qbakz、.qbakze。"), outputCard));

    compressionAlgorithmComboBox_->setEnabled(false);
    encryptionAlgorithmComboBox_->setEnabled(false);

    auto *filterCard = createCard(page, QStringLiteral("cardFilter"), QStringLiteral("Y"), QStringLiteral("筛选规则"));
    auto *filterLayout = qobject_cast<QVBoxLayout *>(filterCard->layout());

    auto *filterGrid = new QGridLayout();
    filterGrid->setHorizontalSpacing(12);
    filterGrid->setVerticalSpacing(10);
    filterGrid->setColumnStretch(1, 1);
    filterGrid->setColumnStretch(3, 1);

    extensionFilterEdit_ = new QLineEdit(filterCard);
    extensionFilterEdit_->setPlaceholderText(QStringLiteral("例如：cpp,h,png；留空表示所有类型"));

    nameFilterEdit_ = new QLineEdit(filterCard);
    nameFilterEdit_->setPlaceholderText(QStringLiteral("文件名包含指定文字；留空表示不限"));

    minSizeSpinBox_ = new QSpinBox(filterCard);
    minSizeSpinBox_->setRange(0, 10 * 1024 * 1024);
    minSizeSpinBox_->setSuffix(QStringLiteral(" KB"));
    minSizeSpinBox_->setSpecialValueText(QStringLiteral("不限"));

    maxSizeSpinBox_ = new QSpinBox(filterCard);
    maxSizeSpinBox_->setRange(0, 10 * 1024 * 1024);
    maxSizeSpinBox_->setSuffix(QStringLiteral(" KB"));
    maxSizeSpinBox_->setSpecialValueText(QStringLiteral("不限"));

    filterGrid->addWidget(createFieldLabel(QStringLiteral("扩展名"), filterCard), 0, 0);
    filterGrid->addWidget(extensionFilterEdit_, 0, 1, 1, 3);
    filterGrid->addWidget(createFieldLabel(QStringLiteral("文件名"), filterCard), 1, 0);
    filterGrid->addWidget(nameFilterEdit_, 1, 1, 1, 3);
    filterGrid->addWidget(createFieldLabel(QStringLiteral("最小大小"), filterCard), 2, 0);
    filterGrid->addWidget(minSizeSpinBox_, 2, 1);
    filterGrid->addWidget(createFieldLabel(QStringLiteral("最大大小"), filterCard), 2, 2);
    filterGrid->addWidget(maxSizeSpinBox_, 2, 3);
    filterLayout->addLayout(filterGrid);
    filterLayout->addWidget(
        createHintLabel(QStringLiteral("未设置筛选时会保留空目录；启用筛选后，只保留包含匹配文件的目录路径。"), filterCard));

    auto *pipelineCard = createCard(page, QStringLiteral("cardPipeline"), QStringLiteral("○"), QStringLiteral("数据流水线"));
    auto *pipelineLayout = qobject_cast<QVBoxLayout *>(pipelineCard->layout());
    backupPipeline_ = new PipelineIndicator(pipelineCard);
    backupPipeline_->setStages({QStringLiteral("源文件"),
                                QStringLiteral("筛选"),
                                QStringLiteral("压缩"),
                                QStringLiteral("加密"),
                                QStringLiteral("写入备份集")});
    pipelineLayout->addWidget(backupPipeline_);

    layout->addWidget(sourceCard);
    layout->addWidget(outputCard);
    layout->addWidget(filterCard);
    layout->addWidget(pipelineCard);
    layout->addStretch();

    connect(fileButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupSourceFile);
    connect(dirButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupSourceDir);
    connect(targetButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupTargetDir);
    connect(backupOutputModeComboBox_, &QComboBox::currentIndexChanged,
            this, [this]()
            {
                const auto mode = static_cast<backup::BackupConfig::OutputMode>(
                    backupOutputModeComboBox_->currentData().toInt());
                const bool compressedMode = mode == backup::BackupConfig::OutputMode::CompressedPackage
                                            || mode == backup::BackupConfig::OutputMode::EncryptedCompressedPackage;
                compressionAlgorithmComboBox_->setEnabled(compressedMode);
                encryptionAlgorithmComboBox_->setEnabled(
                    mode == backup::BackupConfig::OutputMode::EncryptedCompressedPackage); });
    return page;
}

QWidget *MainWindow::createRestorePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *backupCard = createCard(page, QStringLiteral("cardRestoreSet"), QStringLiteral("□"), QStringLiteral("备份集"));
    auto *backupLayout = qobject_cast<QVBoxLayout *>(backupCard->layout());

    backupSetEdit_ = new QLineEdit(backupCard);
    backupSetEdit_->setPlaceholderText(QStringLiteral("选择 backup_时间戳 目录、.qbak、.qbakz 或 .qbakze 文件"));
    auto *backupBrowseButton = createCommandButton(QStringLiteral("选目录"), backupCard);
    auto *backupPackageButton = createCommandButton(QStringLiteral("选备份包"), backupCard);

    auto *backupRow = new QHBoxLayout();
    backupRow->setSpacing(10);
    backupRow->addWidget(backupSetEdit_, 1);
    backupRow->addWidget(backupBrowseButton);
    backupRow->addWidget(backupPackageButton);
    backupLayout->addLayout(backupRow);
    backupLayout->addWidget(
        createHintLabel(QStringLiteral("可以选择程序生成的备份集目录，也可以选择 .qbak、.qbakz 或 .qbakze 单文件备份包。"), backupCard));

    auto *restoreCard = createCard(page, QStringLiteral("cardRestoreTarget"), QStringLiteral("◇"), QStringLiteral("还原目标"));
    auto *restoreLayout = qobject_cast<QVBoxLayout *>(restoreCard->layout());

    restoreTargetEdit_ = new QLineEdit(restoreCard);
    restoreTargetEdit_->setPlaceholderText(QStringLiteral("选择文件还原到的目标目录"));
    auto *restoreBrowseButton = createCommandButton(QStringLiteral("浏览"), restoreCard);

    auto *restoreRow = new QHBoxLayout();
    restoreRow->setSpacing(10);
    restoreRow->addWidget(restoreTargetEdit_, 1);
    restoreRow->addWidget(restoreBrowseButton);
    restoreLayout->addLayout(restoreRow);

    overwriteCheckBox_ = new QCheckBox(QStringLiteral("覆盖目标目录中的同名文件"), restoreCard);
    restoreLayout->addWidget(overwriteCheckBox_);

    auto *pipelineCard = createCard(page, QStringLiteral("cardRestorePipeline"), QStringLiteral("○"), QStringLiteral("数据流水线"));
    auto *pipelineLayout = qobject_cast<QVBoxLayout *>(pipelineCard->layout());
    restorePipeline_ = new PipelineIndicator(pipelineCard);
    restorePipeline_->setStages({QStringLiteral("备份集"),
                                 QStringLiteral("校验"),
                                 QStringLiteral("解密"),
                                 QStringLiteral("解压"),
                                 QStringLiteral("写入目标")});
    pipelineLayout->addWidget(restorePipeline_);

    layout->addWidget(backupCard);
    layout->addWidget(restoreCard);
    layout->addWidget(pipelineCard);
    layout->addStretch();

    connect(backupBrowseButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupSetDir);
    connect(backupPackageButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupPackageFile);
    connect(restoreBrowseButton, &QPushButton::clicked,
            this, &MainWindow::selectRestoreTargetDir);
    return page;
}

QWidget *MainWindow::createLogPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *logCard = createCard(page, QStringLiteral("cardLog"), QStringLiteral("☰"), QStringLiteral("日志"));
    auto *logLayout = qobject_cast<QVBoxLayout *>(logCard->layout());

    logText_ = new QTextEdit(logCard);
    logText_->setObjectName(QStringLiteral("LogText"));
    logText_->setReadOnly(true);
    logText_->setPlaceholderText(QStringLiteral("任务日志会显示在这里，用于追踪备份、还原和校验过程。"));

    logLayout->addWidget(logText_);
    layout->addWidget(logCard);
    return page;
}

void MainWindow::selectBackupSourceFile()
{
    QStringList filters = {QStringLiteral("所有文件 (*)")};
#ifdef Q_OS_WIN
    filters.append(QStringLiteral("Windows 快捷方式 (*.lnk)"));
#endif
    const QString filePath = backup::gui::selectExistingFile(
        this,
        QStringLiteral("选择需要备份的文件或链接"),
        filters);
    if (!filePath.isEmpty())
    {
        backupSourceEdit_->setText(filePath);
    }
}

void MainWindow::selectBackupSourceDir()
{
    const QString dir = backup::gui::selectExistingDirectory(
        this,
        QStringLiteral("选择需要备份的文件夹或目录链接"));
    if (!dir.isEmpty())
    {
        backupSourceEdit_->setText(dir);
    }
}

void MainWindow::selectBackupTargetDir()
{
    const QString dir = backup::gui::selectExistingDirectory(
        this, QStringLiteral("选择备份保存目录"));
    if (!dir.isEmpty())
    {
        backupTargetEdit_->setText(dir);
    }
}

void MainWindow::selectBackupSetDir()
{
    const QString dir = backup::gui::selectExistingDirectory(
        this, QStringLiteral("选择备份集目录"));
    if (!dir.isEmpty())
    {
        backupSetEdit_->setText(dir);
    }
}

void MainWindow::selectBackupPackageFile()
{
    const QStringList filters = {
        QStringLiteral("备份包 (*.qbak *.qbakz *.qbakze)"),
        QStringLiteral("qbak 备份包 (*.qbak)"),
        QStringLiteral("qbakz 压缩备份包 (*.qbakz)"),
        QStringLiteral("qbakze 加密备份包 (*.qbakze)"),
        QStringLiteral("所有文件 (*)")
    };
    const QString filePath = backup::gui::selectExistingFile(
        this,
        QStringLiteral("选择备份包"),
        filters);
    if (!filePath.isEmpty())
    {
        backupSetEdit_->setText(filePath);
    }
}

void MainWindow::selectRestoreTargetDir()
{
    const QString dir = backup::gui::selectExistingDirectory(
        this, QStringLiteral("选择还原目标目录"));
    if (!dir.isEmpty())
    {
        restoreTargetEdit_->setText(dir);
    }
}

void MainWindow::startBackup()
{
    if (backupManager_->isRunning())
    {
        showThemedMessage(this,
                          QMessageBox::Information,
                          QStringLiteral("提示"),
                          QStringLiteral("当前已有任务在运行。"));
        return;
    }

    const QString sourcePath = backupSourceEdit_->text().trimmed();
    const QString targetRootDir = backupTargetEdit_->text().trimmed();
    if (sourcePath.isEmpty() || targetRootDir.isEmpty())
    {
        showThemedMessage(this,
                          QMessageBox::Warning,
                          QStringLiteral("提示"),
                          QStringLiteral("请先选择备份源和备份保存目录。"));
        return;
    }

    const int minSizeKb = minSizeSpinBox_->value();
    const int maxSizeKb = maxSizeSpinBox_->value();
    if (minSizeKb > 0 && maxSizeKb > 0 && minSizeKb > maxSizeKb)
    {
        showThemedMessage(this,
                          QMessageBox::Warning,
                          QStringLiteral("提示"),
                          QStringLiteral("最小文件大小不能大于最大文件大小。"));
        return;
    }

    backup::BackupConfig config;
    config.sourcePath = sourcePath;
    config.targetRootDir = targetRootDir;
    config.outputMode = static_cast<backup::BackupConfig::OutputMode>(
        backupOutputModeComboBox_->currentData().toInt());
    config.compressionAlgorithm = static_cast<backup::CompressionAlgorithm>(
        compressionAlgorithmComboBox_->currentData().toInt());
    config.encryptionAlgorithm = static_cast<backup::EncryptionAlgorithm>(
        encryptionAlgorithmComboBox_->currentData().toInt());
    config.filter.extensions = parseExtensionList(extensionFilterEdit_->text());
    config.filter.nameKeyword = nameFilterEdit_->text().trimmed();
    config.filter.minSizeBytes = kilobytesToBytes(minSizeKb);
    config.filter.maxSizeBytes = kilobytesToBytes(maxSizeKb);

    if (config.outputMode == backup::BackupConfig::OutputMode::EncryptedCompressedPackage)
    {
        config.encryptionPassword = promptPassword(this, QStringLiteral("设置加密密码"), true);
        if (config.encryptionPassword.isEmpty())
        {
            return;
        }
    }

    activeTask_ = ActiveTask::Backup;
    if (backupPipeline_ != nullptr)
    {
        backupPipeline_->setStage(0);
    }
    appendLog(QStringLiteral("准备开始备份。"));
    handleProgressChanged(0);
    backupManager_->startBackup(config);
    clearPassword(&config.encryptionPassword);
}

void MainWindow::startRestore()
{
    if (backupManager_->isRunning())
    {
        showThemedMessage(this,
                          QMessageBox::Information,
                          QStringLiteral("提示"),
                          QStringLiteral("当前已有任务在运行。"));
        return;
    }

    const QString backupDir = backupSetEdit_->text().trimmed();
    const QString restoreDir = restoreTargetEdit_->text().trimmed();
    if (backupDir.isEmpty() || restoreDir.isEmpty())
    {
        showThemedMessage(this,
                          QMessageBox::Warning,
                          QStringLiteral("提示"),
                          QStringLiteral("请先选择备份集目录和还原目标目录。"));
        return;
    }

    backup::RestoreConfig config;
    config.backupDir = backupDir;
    config.restoreDir = restoreDir;
    config.overwriteExisting = overwriteCheckBox_->isChecked();

    if (backup::EncryptionArchive::isEncryptedPath(backupDir))
    {
        config.encryptionPassword = promptPassword(this, QStringLiteral("输入解密密码"), false);
        if (config.encryptionPassword.isEmpty())
        {
            return;
        }
    }

    activeTask_ = ActiveTask::Restore;
    if (restorePipeline_ != nullptr)
    {
        restorePipeline_->setStage(0);
    }
    appendLog(QStringLiteral("准备开始还原。"));
    handleProgressChanged(0);
    backupManager_->startRestore(config);
    clearPassword(&config.encryptionPassword);
}

void MainWindow::handleTaskFinished(bool success, const QString &message)
{
    appendLog(message);
    if (success)
    {
        if (activeTask_ == ActiveTask::Backup && backupPipeline_ != nullptr)
        {
            backupPipeline_->setStage(4);
        }
        else if (activeTask_ == ActiveTask::Restore && restorePipeline_ != nullptr)
        {
            restorePipeline_->setStage(4);
        }
    }
    updateStatusPill(activeTask_, success);
    lastTask_ = activeTask_;

    if (success)
    {
        showThemedMessage(this,
                          QMessageBox::Information,
                          QStringLiteral("完成"),
                          message);
    }
    else
    {
        showThemedMessage(this,
                          QMessageBox::Critical,
                          QStringLiteral("失败"),
                          message);
    }
    activeTask_ = ActiveTask::None;
    updateDisplayedProgress();
}

void MainWindow::setBusy(bool busy)
{
    if (primaryActionButton_ != nullptr)
    {
        const bool actionPage = stackedWidget_ != nullptr && (stackedWidget_->currentIndex() == 0 || stackedWidget_->currentIndex() == 1);
        primaryActionButton_->setEnabled(!busy && actionPage);
    }
}

void MainWindow::appendLog(const QString &message)
{
    updatePipelineFromLog(message);

    if (logText_ == nullptr)
    {
        return;
    }

    const QString color = logColorForMessage(message);
    const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    const QString timestampColor = QString::fromLatin1(backup::gui::ThemeColors::TextMuted);
    const QString textColor = QString::fromLatin1(backup::gui::ThemeColors::TextPrimary);
    QString escapedMessage = message.toHtmlEscaped();
    escapedMessage.replace(QLatin1Char('\n'), QStringLiteral("<br/>"));

    logText_->append(QStringLiteral(
                         "<table cellspacing=\"0\" cellpadding=\"0\" width=\"100%\">"
                         "<tr>"
                         "<td width=\"4\" bgcolor=\"%1\"></td>"
                         "<td width=\"10\"></td>"
                         "<td>"
                         "<span style=\"font-family:'JetBrains Mono','Cascadia Mono',Consolas; color:%2;\">%3</span>"
                         "<span style=\"color:%4;\">  %5</span>"
                         "</td>"
                         "</tr>"
                         "</table>")
                         .arg(color, timestampColor, timestamp, textColor, escapedMessage));
}

void MainWindow::switchPage(int index)
{
    if (stackedWidget_ == nullptr)
    {
        return;
    }
    stackedWidget_->setCurrentIndex(index);
    updateNavigation(index);
    updateDisplayedProgress();
    if (primaryActionButton_ != nullptr)
    {
        const bool backupPage = index == 0;
        const bool restorePage = index == 1;
        primaryActionButton_->setVisible(backupPage || restorePage);
        primaryActionButton_->setEnabled(!backupManager_->isRunning() && (backupPage || restorePage));
        if (backupPage)
        {
            primaryActionButton_->setText(QStringLiteral("开始备份"));
        }
        else if (restorePage)
        {
            primaryActionButton_->setText(QStringLiteral("开始还原"));
        }
    }
}

void MainWindow::updateNavigation(int index)
{
    if (backupNavButton_ != nullptr)
    {
        backupNavButton_->setChecked(index == 0);
    }
    if (restoreNavButton_ != nullptr)
    {
        restoreNavButton_->setChecked(index == 1);
    }
    if (logNavButton_ != nullptr)
    {
        logNavButton_->setChecked(index == 2);
    }
    if (automationNavButton_ != nullptr)
    {
        automationNavButton_->setChecked(index == 3);
    }
}

void MainWindow::handleProgressChanged(int percent)
{
    const int boundedPercent = qBound(0, percent, 100);
    if (activeTask_ == ActiveTask::Backup)
    {
        backupProgress_ = boundedPercent;
    }
    else if (activeTask_ == ActiveTask::Restore)
    {
        restoreProgress_ = boundedPercent;
    }
    updateDisplayedProgress();
}

void MainWindow::updateDisplayedProgress()
{
    int percent = 0;
    const int pageIndex = stackedWidget_ != nullptr ? stackedWidget_->currentIndex() : 0;
    if (pageIndex == 0)
    {
        percent = backupProgress_;
    }
    else if (pageIndex == 1)
    {
        percent = restoreProgress_;
    }
    else if (pageIndex == 3)
    {
        percent = automaticProgress_;
    }
    else
    {
        const ActiveTask task = activeTask_ != ActiveTask::None ? activeTask_ : lastTask_;
        percent = task == ActiveTask::Backup
                      ? backupProgress_
                      : (task == ActiveTask::Restore ? restoreProgress_ : 0);
    }

    if (progressBar_ != nullptr)
    {
        progressBar_->setValue(percent);
    }
    if (progressPercentLabel_ != nullptr)
    {
        progressPercentLabel_->setText(QStringLiteral("%1%").arg(percent));
    }
}

void MainWindow::updatePipelineFromLog(const QString &message)
{
    if (activeTask_ == ActiveTask::Backup && backupPipeline_ != nullptr)
    {
        if (message.contains(QStringLiteral("备份完成")))
        {
            backupPipeline_->advanceToStage(4);
        }
        else if (message.contains(QStringLiteral("加密")))
        {
            backupPipeline_->advanceToStage(3);
        }
        else if (message.contains(QStringLiteral("压缩")))
        {
            backupPipeline_->advanceToStage(2);
        }
        else if (message.contains(QStringLiteral("备份目录："))
                 || message.contains(QStringLiteral("已记录"))
                 || message.contains(QStringLiteral("已备份"))
                 || message.contains(QStringLiteral("生成 qbak"))
                 || message.contains(QStringLiteral("筛选")))
        {
            backupPipeline_->advanceToStage(1);
        }
        else if (message.contains(QStringLiteral("扫描")))
        {
            backupPipeline_->advanceToStage(0);
        }
        return;
    }

    if (activeTask_ == ActiveTask::Restore && restorePipeline_ != nullptr)
    {
        if (message.contains(QStringLiteral("还原完成")))
        {
            restorePipeline_->advanceToStage(4);
        }
        else if (message.contains(QStringLiteral("正在还原"))
                 || message.contains(QStringLiteral("已还原")))
        {
            restorePipeline_->advanceToStage(4);
        }
        else if (message.contains(QStringLiteral("解压"))
                 || message.contains(QStringLiteral("解包")))
        {
            restorePipeline_->advanceToStage(3);
        }
        else if (message.contains(QStringLiteral("解密")))
        {
            restorePipeline_->advanceToStage(2);
        }
        else if (message.contains(QStringLiteral("校验"))
                 || message.contains(QStringLiteral("预检查")))
        {
            restorePipeline_->advanceToStage(1);
        }
    }
}

void MainWindow::updateStatusPill(ActiveTask task, bool success)
{
    if (statusPillLabel_ == nullptr)
    {
        return;
    }

    QString taskName;
    switch (task)
    {
    case ActiveTask::Backup:
        taskName = QStringLiteral("备份");
        break;
    case ActiveTask::Restore:
        taskName = QStringLiteral("还原");
        break;
    case ActiveTask::None:
        taskName = QStringLiteral("任务");
        break;
    }

    const QString statusText = success ? QStringLiteral("成功") : QStringLiteral("失败");
    const QString statusColor = QString::fromLatin1(success
                                                        ? backup::gui::ThemeColors::StateSuccess
                                                        : backup::gui::ThemeColors::StateError);
    statusPillLabel_->setText(
        QStringLiteral("<span style=\"color:%1;\">●</span> 最近%2 刚刚 · %3")
            .arg(statusColor, taskName, statusText));
}

void MainWindow::setupSystemTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }

    QApplication::setQuitOnLastWindowClosed(false);
    trayIcon_ = new QSystemTrayIcon(windowIcon(), this);
    trayIcon_->setToolTip(QStringLiteral("Aegis 数据备份系统"));
    auto *trayMenu = new QMenu(this);
    QAction *openAction = trayMenu->addAction(QStringLiteral("打开 Aegis"));
    trayMenu->addSeparator();
    QAction *backupAction = trayMenu->addAction(QStringLiteral("文件备份"));
    QAction *restoreAction = trayMenu->addAction(QStringLiteral("备份恢复"));
    QAction *scheduledAction = trayMenu->addAction(QStringLiteral("定时备份"));
    QAction *realtimeAction = trayMenu->addAction(QStringLiteral("实时备份"));
    trayMenu->addSeparator();
    QAction *exitAction = trayMenu->addAction(QStringLiteral("退出"));
    trayIcon_->setContextMenu(trayMenu);

    const auto showMainWindow = [this]() {
        showNormal();
        raise();
        activateWindow();
    };
    connect(openAction, &QAction::triggered, this, showMainWindow);
    connect(backupAction, &QAction::triggered, this, [this, showMainWindow]() {
        switchPage(0);
        showMainWindow();
    });
    connect(restoreAction, &QAction::triggered, this, [this, showMainWindow]() {
        switchPage(1);
        showMainWindow();
    });
    connect(scheduledAction, &QAction::triggered, this, [this, showMainWindow]() {
        switchPage(3);
        if (automationPage_ != nullptr) {
            automationPage_->showScheduledTab();
        }
        showMainWindow();
    });
    connect(realtimeAction, &QAction::triggered, this, [this, showMainWindow]() {
        switchPage(3);
        if (automationPage_ != nullptr) {
            automationPage_->showRealtimeTab();
        }
        showMainWindow();
    });
    connect(exitAction, &QAction::triggered, this, [this]() {
        allowClose_ = true;
        automaticBackupService_->stop();
        QApplication::quit();
    });
    connect(trayIcon_, &QSystemTrayIcon::activated,
            this, [showMainWindow](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger
                    || reason == QSystemTrayIcon::DoubleClick) {
                    showMainWindow();
                }
            });
    trayIcon_->show();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!allowClose_ && trayIcon_ != nullptr && trayIcon_->isVisible()) {
        event->ignore();
        hide();
        if (!trayHintShown_) {
            trayIcon_->showMessage(QStringLiteral("Aegis 仍在运行"),
                                   QStringLiteral("定时与实时备份将在系统托盘中继续工作。"),
                                   QSystemTrayIcon::Information,
                                   3000);
            trayHintShown_ = true;
        }
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::updateAutomaticStatus(const QString &taskId, const QString &status)
{
    if (statusPillLabel_ == nullptr) {
        return;
    }
    const bool failed = status.contains(QStringLiteral("失败"));
    const bool success = status.startsWith(QStringLiteral("成功"));
    const char *color = failed ? backup::gui::ThemeColors::StateError
                               : (success ? backup::gui::ThemeColors::StateSuccess
                                          : backup::gui::ThemeColors::AccentTeal);
    QString taskType = QStringLiteral("自动备份");
    for (const backup::ScheduledBackupTask &task : automaticBackupService_->scheduledTasks()) {
        if (task.id == taskId) {
            taskType = QStringLiteral("定时备份");
            break;
        }
    }
    for (const backup::RealtimeBackupTask &task : automaticBackupService_->realtimeTasks()) {
        if (task.id == taskId) {
            taskType = QStringLiteral("实时备份");
            break;
        }
    }
    statusPillLabel_->setText(
        QStringLiteral("<span style=\"color:%1;\">●</span> %2 · %3")
            .arg(QString::fromLatin1(color), taskType, status));
}
