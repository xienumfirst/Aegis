#include "gui/MainWindow.h"

#include "core/CompressionStrategy.h"
#include "core/EncryptionStrategy.h"
#include "core/BackupTypes.h"
#include "service/BackupManager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QPushButton *createCommandButton(const QString &text, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setMinimumHeight(34);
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

QStringList parseExtensionList(const QString &text)
{
    QStringList extensions;
    const QStringList parts = text.split(QRegularExpression("[,;，；\\s]+"), Qt::SkipEmptyParts);
    for (QString extension : parts) {
        extension = extension.trimmed();
        if (!extension.isEmpty()) {
            extensions.append(extension);
        }
    }
    return extensions;
}

qint64 kilobytesToBytes(int kilobytes)
{
    return kilobytes > 0 ? static_cast<qint64>(kilobytes) * 1024 : -1;
}

void clearPassword(QByteArray *password)
{
    if (password == nullptr || password->isEmpty()) {
        return;
    }
    password->fill('\0');
    password->clear();
}

QByteArray promptPassword(QWidget *parent, const QString &title, bool confirmPassword)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setModal(true);

    auto *layout = new QVBoxLayout(&dialog);
    auto *gridLayout = new QGridLayout();

    auto *passwordEdit = new QLineEdit(&dialog);
    passwordEdit->setEchoMode(QLineEdit::Password);
    passwordEdit->setMinimumWidth(300);
    QLineEdit *confirmEdit = nullptr;
    if (confirmPassword) {
        confirmEdit = new QLineEdit(&dialog);
        confirmEdit->setEchoMode(QLineEdit::Password);
    }
    auto *showPasswordCheckBox = new QCheckBox(QStringLiteral("显示密码"), &dialog);

    gridLayout->addWidget(new QLabel(QStringLiteral("密码："), &dialog), 0, 0);
    gridLayout->addWidget(passwordEdit, 0, 1);
    if (confirmPassword) {
        gridLayout->addWidget(new QLabel(QStringLiteral("确认密码："), &dialog), 1, 0);
        gridLayout->addWidget(confirmEdit, 1, 1);
    }
    gridLayout->addWidget(showPasswordCheckBox, confirmPassword ? 2 : 1, 1);

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addLayout(gridLayout);
    layout->addWidget(buttonBox);

    QObject::connect(showPasswordCheckBox, &QCheckBox::toggled,
                     &dialog, [passwordEdit, confirmEdit](bool checked) {
                         const QLineEdit::EchoMode mode = checked ? QLineEdit::Normal
                                                                  : QLineEdit::Password;
                         passwordEdit->setEchoMode(mode);
                         if (confirmEdit != nullptr) {
                             confirmEdit->setEchoMode(mode);
                         }
                      });
    QObject::connect(buttonBox, &QDialogButtonBox::rejected,
                     &dialog, &QDialog::reject);
    QObject::connect(buttonBox, &QDialogButtonBox::accepted,
                     &dialog, [&dialog, passwordEdit, confirmEdit, confirmPassword]() {
                         if (passwordEdit->text().isEmpty()) {
                             QMessageBox::warning(&dialog,
                                                  QStringLiteral("提示"),
                                                  QStringLiteral("密码不能为空。"));
                             return;
                         }
                         if (confirmPassword
                                 && confirmEdit != nullptr
                                 && passwordEdit->text() != confirmEdit->text()) {
                             QMessageBox::warning(&dialog,
                                                  QStringLiteral("提示"),
                                                  QStringLiteral("两次输入的密码不一致。"));
                             return;
                         }
                         dialog.accept();
                     });

    if (dialog.exec() != QDialog::Accepted) {
        passwordEdit->clear();
        if (confirmEdit != nullptr) {
            confirmEdit->clear();
        }
        return {};
    }
    QByteArray password = passwordEdit->text().toUtf8();
    passwordEdit->clear();
    if (confirmEdit != nullptr) {
        confirmEdit->clear();
    }
    return password;
}

QString selectDirectoryWithQtDialog(QWidget *parent, const QString &title)
{
    QFileDialog dialog(parent, title);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    dialog.setOption(QFileDialog::DontResolveSymlinks, true);
#ifdef Q_OS_WIN
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
#endif

    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty()) {
        return dialog.selectedFiles().first();
    }
    return {};
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      backupManager_(new backup::BackupManager(this))
{
    auto *centralWidget = new QWidget(this);
    centralWidget->setObjectName(QStringLiteral("Root"));

    auto *mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setContentsMargins(22, 18, 22, 18);
    mainLayout->setSpacing(14);

    auto *titleLabel = new QLabel(QStringLiteral("BackupMaster"), this);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(titleFont.pointSize() + 8);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);

    auto *subtitleLabel = createHintLabel(
        QStringLiteral("面向课程实验的数据备份工具：选择文件或文件夹，生成可校验、可还原的备份集。"),
        this);

    tabWidget_ = new QTabWidget(this);
    tabWidget_->addTab(createBackupPage(), QStringLiteral("备份"));
    tabWidget_->addTab(createRestorePage(), QStringLiteral("还原"));
    tabWidget_->addTab(createLogPage(), QStringLiteral("日志"));

    progressBar_ = new QProgressBar(this);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setTextVisible(true);

    mainLayout->addWidget(titleLabel);
    mainLayout->addWidget(subtitleLabel);
    mainLayout->addWidget(tabWidget_, 1);
    mainLayout->addWidget(progressBar_);

    setCentralWidget(centralWidget);
    setWindowTitle(QStringLiteral("BackupMaster 数据备份系统"));
    resize(980, 640);

    setStyleSheet(QStringLiteral(R"(
        QWidget#Root {
            background: #f4f6f8;
            color: #1f2933;
            font-size: 14px;
        }
        QTabWidget::pane {
            border: 1px solid #d7dee8;
            border-radius: 6px;
            background: #ffffff;
        }
        QTabBar::tab {
            background: #e8edf3;
            border: 1px solid #d7dee8;
            padding: 8px 18px;
            margin-right: 4px;
            border-top-left-radius: 6px;
            border-top-right-radius: 6px;
        }
        QTabBar::tab:selected {
            background: #ffffff;
            border-bottom-color: #ffffff;
            color: #0f5da8;
        }
        QGroupBox {
            border: 1px solid #d7dee8;
            border-radius: 6px;
            margin-top: 12px;
            padding: 18px 14px 14px 14px;
            background: #ffffff;
            font-weight: 600;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 12px;
            padding: 0 6px;
        }
        QLineEdit, QTextEdit {
            border: 1px solid #cbd5df;
            border-radius: 5px;
            padding: 7px 9px;
            background: #ffffff;
        }
        QPushButton {
            border: 1px solid #b8c5d4;
            border-radius: 5px;
            padding: 7px 14px;
            background: #f8fafc;
        }
        QPushButton:hover {
            background: #edf4fb;
            border-color: #7ca7cf;
        }
        QPushButton#PrimaryButton {
            color: white;
            background: #1769aa;
            border-color: #1769aa;
            font-weight: 600;
        }
        QPushButton#PrimaryButton:hover {
            background: #0f5d98;
        }
        QLabel#HintLabel {
            color: #5e6b78;
        }
        QProgressBar {
            border: 1px solid #cbd5df;
            border-radius: 5px;
            background: #ffffff;
            height: 18px;
            text-align: center;
        }
        QProgressBar::chunk {
            border-radius: 4px;
            background: #2f80c0;
        }
    )"));

    connect(backupManager_, &backup::BackupManager::progressChanged,
            progressBar_, &QProgressBar::setValue);
    connect(backupManager_, &backup::BackupManager::logMessage,
            this, &MainWindow::appendLog);
    connect(backupManager_, &backup::BackupManager::taskFinished,
            this, &MainWindow::handleTaskFinished);
    connect(backupManager_, &backup::BackupManager::runningChanged,
            this, &MainWindow::setBusy);
}

MainWindow::~MainWindow() = default;

QWidget *MainWindow::createBackupPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(14);

    auto *sourceGroup = new QGroupBox(QStringLiteral("备份源"), page);
    auto *sourceLayout = new QGridLayout(sourceGroup);
    sourceLayout->setColumnStretch(1, 1);

    backupSourceEdit_ = new QLineEdit(sourceGroup);
    backupSourceEdit_->setPlaceholderText(QStringLiteral("可以选择单个文件，也可以选择整个文件夹"));

    auto *fileButton = createCommandButton(QStringLiteral("选文件"), sourceGroup);
    auto *dirButton = createCommandButton(QStringLiteral("选文件夹"), sourceGroup);

    sourceLayout->addWidget(new QLabel(QStringLiteral("源路径："), sourceGroup), 0, 0);
    sourceLayout->addWidget(backupSourceEdit_, 0, 1);
    sourceLayout->addWidget(fileButton, 0, 2);
    sourceLayout->addWidget(dirButton, 0, 3);
    sourceLayout->addWidget(
        createHintLabel(QStringLiteral("单文件备份会保留文件名；文件夹备份会保留目录树结构。"), sourceGroup),
        1,
        1,
        1,
        3);

    auto *targetGroup = new QGroupBox(QStringLiteral("备份输出"), page);
    auto *targetLayout = new QGridLayout(targetGroup);
    targetLayout->setColumnStretch(1, 1);

    backupTargetEdit_ = new QLineEdit(targetGroup);
    backupTargetEdit_->setPlaceholderText(QStringLiteral("选择保存备份集的父目录"));
    backupOutputModeComboBox_ = new QComboBox(targetGroup);
    backupOutputModeComboBox_->addItem(QStringLiteral("目录备份"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::Directory));
    backupOutputModeComboBox_->addItem(QStringLiteral("打包备份（.qbak）"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::Package));
    backupOutputModeComboBox_->addItem(QStringLiteral("压缩包备份（.qbakz）"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::CompressedPackage));
    backupOutputModeComboBox_->addItem(QStringLiteral("加密压缩包备份（.qbakze）"),
                                       static_cast<int>(backup::BackupConfig::OutputMode::EncryptedCompressedPackage));
    compressionAlgorithmComboBox_ = new QComboBox(targetGroup);
    for (backup::CompressionAlgorithm algorithm : backup::CompressionStrategyFactory::supportedAlgorithms()) {
        compressionAlgorithmComboBox_->addItem(backup::CompressionStrategyFactory::displayName(algorithm),
                                               static_cast<int>(algorithm));
    }
    encryptionAlgorithmComboBox_ = new QComboBox(targetGroup);
    for (backup::EncryptionAlgorithm algorithm : backup::EncryptionStrategyFactory::supportedAlgorithms()) {
        encryptionAlgorithmComboBox_->addItem(backup::EncryptionStrategyFactory::displayName(algorithm),
                                              static_cast<int>(algorithm));
    }
    auto *targetButton = createCommandButton(QStringLiteral("浏览"), targetGroup);

    targetLayout->addWidget(new QLabel(QStringLiteral("备份方式："), targetGroup), 0, 0);
    targetLayout->addWidget(backupOutputModeComboBox_, 0, 1, 1, 2);
    targetLayout->addWidget(new QLabel(QStringLiteral("压缩算法："), targetGroup), 1, 0);
    targetLayout->addWidget(compressionAlgorithmComboBox_, 1, 1, 1, 2);
    targetLayout->addWidget(new QLabel(QStringLiteral("加密算法："), targetGroup), 2, 0);
    targetLayout->addWidget(encryptionAlgorithmComboBox_, 2, 1, 1, 2);
    targetLayout->addWidget(new QLabel(QStringLiteral("保存到："), targetGroup), 3, 0);
    targetLayout->addWidget(backupTargetEdit_, 3, 1);
    targetLayout->addWidget(targetButton, 3, 2);
    targetLayout->addWidget(
        createHintLabel(QStringLiteral("目录备份会生成 backup_时间戳 目录；打包备份生成 .qbak；压缩包备份生成 .qbakz；加密备份生成 .qbakze。"), targetGroup),
        4,
        1,
        1,
        2);
    compressionAlgorithmComboBox_->setEnabled(false);
    encryptionAlgorithmComboBox_->setEnabled(false);

    auto *filterGroup = new QGroupBox(QStringLiteral("筛选规则"), page);
    auto *filterLayout = new QGridLayout(filterGroup);
    filterLayout->setColumnStretch(1, 1);
    filterLayout->setColumnStretch(3, 1);

    extensionFilterEdit_ = new QLineEdit(filterGroup);
    extensionFilterEdit_->setPlaceholderText(QStringLiteral("例如：cpp,h,png；留空表示所有类型"));

    nameFilterEdit_ = new QLineEdit(filterGroup);
    nameFilterEdit_->setPlaceholderText(QStringLiteral("文件名包含指定文字；留空表示不限"));

    minSizeSpinBox_ = new QSpinBox(filterGroup);
    minSizeSpinBox_->setRange(0, 10 * 1024 * 1024);
    minSizeSpinBox_->setSuffix(QStringLiteral(" KB"));
    minSizeSpinBox_->setSpecialValueText(QStringLiteral("不限"));

    maxSizeSpinBox_ = new QSpinBox(filterGroup);
    maxSizeSpinBox_->setRange(0, 10 * 1024 * 1024);
    maxSizeSpinBox_->setSuffix(QStringLiteral(" KB"));
    maxSizeSpinBox_->setSpecialValueText(QStringLiteral("不限"));

    filterLayout->addWidget(new QLabel(QStringLiteral("扩展名："), filterGroup), 0, 0);
    filterLayout->addWidget(extensionFilterEdit_, 0, 1, 1, 3);
    filterLayout->addWidget(new QLabel(QStringLiteral("文件名："), filterGroup), 1, 0);
    filterLayout->addWidget(nameFilterEdit_, 1, 1, 1, 3);
    filterLayout->addWidget(new QLabel(QStringLiteral("最小大小："), filterGroup), 2, 0);
    filterLayout->addWidget(minSizeSpinBox_, 2, 1);
    filterLayout->addWidget(new QLabel(QStringLiteral("最大大小："), filterGroup), 2, 2);
    filterLayout->addWidget(maxSizeSpinBox_, 2, 3);
    filterLayout->addWidget(
        createHintLabel(QStringLiteral("未设置筛选时会保留空目录；启用筛选后，只保留包含匹配文件的目录路径。"), filterGroup),
        3,
        1,
        1,
        3);

    auto *backupButton = createCommandButton(QStringLiteral("开始备份"), page);
    backupButton->setObjectName(QStringLiteral("PrimaryButton"));

    layout->addWidget(sourceGroup);
    layout->addWidget(targetGroup);
    layout->addWidget(filterGroup);
    layout->addStretch();
    layout->addWidget(backupButton, 0, Qt::AlignRight);

    connect(fileButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupSourceFile);
    connect(dirButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupSourceDir);
    connect(targetButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupTargetDir);
    connect(backupOutputModeComboBox_, &QComboBox::currentIndexChanged,
            this, [this]() {
                const auto mode = static_cast<backup::BackupConfig::OutputMode>(
                    backupOutputModeComboBox_->currentData().toInt());
                const bool compressedMode = mode == backup::BackupConfig::OutputMode::CompressedPackage
                                            || mode == backup::BackupConfig::OutputMode::EncryptedCompressedPackage;
                compressionAlgorithmComboBox_->setEnabled(
                    compressedMode);
                encryptionAlgorithmComboBox_->setEnabled(
                    mode == backup::BackupConfig::OutputMode::EncryptedCompressedPackage);
            });
    connect(backupButton, &QPushButton::clicked,
            this, &MainWindow::startBackup);

    return page;
}

QWidget *MainWindow::createRestorePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(14);

    auto *backupGroup = new QGroupBox(QStringLiteral("备份集"), page);
    auto *backupLayout = new QGridLayout(backupGroup);
    backupLayout->setColumnStretch(1, 1);

    backupSetEdit_ = new QLineEdit(backupGroup);
    backupSetEdit_->setPlaceholderText(QStringLiteral("选择 backup_时间戳 目录、.qbak、.qbakz 或 .qbakze 文件"));
    auto *backupBrowseButton = createCommandButton(QStringLiteral("选目录"), backupGroup);
    auto *backupPackageButton = createCommandButton(QStringLiteral("选备份包"), backupGroup);

    backupLayout->addWidget(new QLabel(QStringLiteral("备份集路径："), backupGroup), 0, 0);
    backupLayout->addWidget(backupSetEdit_, 0, 1);
    backupLayout->addWidget(backupBrowseButton, 0, 2);
    backupLayout->addWidget(backupPackageButton, 0, 3);
    backupLayout->addWidget(
        createHintLabel(QStringLiteral("可以选择程序生成的备份集目录，也可以选择 .qbak、.qbakz 或 .qbakze 单文件备份包。"), backupGroup),
        1,
        1,
        1,
        3);

    auto *restoreGroup = new QGroupBox(QStringLiteral("还原目标"), page);
    auto *restoreLayout = new QGridLayout(restoreGroup);
    restoreLayout->setColumnStretch(1, 1);

    restoreTargetEdit_ = new QLineEdit(restoreGroup);
    restoreTargetEdit_->setPlaceholderText(QStringLiteral("选择文件还原到的目标目录"));
    auto *restoreBrowseButton = createCommandButton(QStringLiteral("浏览"), restoreGroup);

    overwriteCheckBox_ = new QCheckBox(QStringLiteral("覆盖目标目录中的同名文件"), restoreGroup);

    restoreLayout->addWidget(new QLabel(QStringLiteral("还原到："), restoreGroup), 0, 0);
    restoreLayout->addWidget(restoreTargetEdit_, 0, 1);
    restoreLayout->addWidget(restoreBrowseButton, 0, 2);
    restoreLayout->addWidget(overwriteCheckBox_, 1, 1, 1, 2);

    auto *restoreButton = createCommandButton(QStringLiteral("开始还原"), page);
    restoreButton->setObjectName(QStringLiteral("PrimaryButton"));

    layout->addWidget(backupGroup);
    layout->addWidget(restoreGroup);
    layout->addStretch();
    layout->addWidget(restoreButton, 0, Qt::AlignRight);

    connect(backupBrowseButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupSetDir);
    connect(backupPackageButton, &QPushButton::clicked,
            this, &MainWindow::selectBackupPackageFile);
    connect(restoreBrowseButton, &QPushButton::clicked,
            this, &MainWindow::selectRestoreTargetDir);
    connect(restoreButton, &QPushButton::clicked,
            this, &MainWindow::startRestore);

    return page;
}

QWidget *MainWindow::createLogPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(18, 18, 18, 18);

    logText_ = new QTextEdit(page);
    logText_->setReadOnly(true);
    logText_->setPlaceholderText(QStringLiteral("备份和还原日志会显示在这里。"));

    layout->addWidget(logText_);
    return page;
}

void MainWindow::selectBackupSourceFile()
{
    QFileDialog dialog(this, QStringLiteral("选择需要备份的文件或链接"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setOption(QFileDialog::DontResolveSymlinks, true);
#ifdef Q_OS_WIN
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setNameFilters({
        QStringLiteral("所有文件 (*)"),
        QStringLiteral("Windows 快捷方式 (*.lnk)")
    });
#endif

    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty()) {
        backupSourceEdit_->setText(dialog.selectedFiles().first());
    }
}

void MainWindow::selectBackupSourceDir()
{
    const QString dir = selectDirectoryWithQtDialog(
        this,
        QStringLiteral("选择需要备份的文件夹或目录链接"));
    if (!dir.isEmpty()) {
        backupSourceEdit_->setText(dir);
    }
}

void MainWindow::selectBackupTargetDir()
{
    const QString dir = selectDirectoryWithQtDialog(this, QStringLiteral("选择备份保存目录"));
    if (!dir.isEmpty()) {
        backupTargetEdit_->setText(dir);
    }
}

void MainWindow::selectBackupSetDir()
{
    const QString dir = selectDirectoryWithQtDialog(this, QStringLiteral("选择备份集目录"));
    if (!dir.isEmpty()) {
        backupSetEdit_->setText(dir);
    }
}

void MainWindow::selectBackupPackageFile()
{
    QFileDialog dialog(this, QStringLiteral("选择备份包"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters({
        QStringLiteral("备份包 (*.qbak *.qbakz *.qbakze)"),
        QStringLiteral("qbak 备份包 (*.qbak)"),
        QStringLiteral("qbakz 压缩备份包 (*.qbakz)"),
        QStringLiteral("qbakze 加密备份包 (*.qbakze)"),
        QStringLiteral("所有文件 (*)")
    });
#ifdef Q_OS_WIN
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
#endif

    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty()) {
        backupSetEdit_->setText(dialog.selectedFiles().first());
    }
}

void MainWindow::selectRestoreTargetDir()
{
    const QString dir = selectDirectoryWithQtDialog(this, QStringLiteral("选择还原目标目录"));
    if (!dir.isEmpty()) {
        restoreTargetEdit_->setText(dir);
    }
}

void MainWindow::startBackup()
{
    if (backupManager_->isRunning()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前已有任务在运行。"));
        return;
    }

    const QString sourcePath = backupSourceEdit_->text().trimmed();
    const QString targetRootDir = backupTargetEdit_->text().trimmed();
    if (sourcePath.isEmpty() || targetRootDir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先选择备份源和备份保存目录。"));
        return;
    }

    const int minSizeKb = minSizeSpinBox_->value();
    const int maxSizeKb = maxSizeSpinBox_->value();
    if (minSizeKb > 0 && maxSizeKb > 0 && minSizeKb > maxSizeKb) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("最小文件大小不能大于最大文件大小。"));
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

    if (config.outputMode == backup::BackupConfig::OutputMode::EncryptedCompressedPackage) {
        config.encryptionPassword = promptPassword(this, QStringLiteral("设置加密密码"), true);
        if (config.encryptionPassword.isEmpty()) {
            return;
        }
    }

    appendLog(QStringLiteral("准备开始备份。"));
    progressBar_->setValue(0);
    tabWidget_->setCurrentIndex(2);
    backupManager_->startBackup(config);
    clearPassword(&config.encryptionPassword);
}

void MainWindow::startRestore()
{
    if (backupManager_->isRunning()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前已有任务在运行。"));
        return;
    }

    const QString backupDir = backupSetEdit_->text().trimmed();
    const QString restoreDir = restoreTargetEdit_->text().trimmed();
    if (backupDir.isEmpty() || restoreDir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先选择备份集目录和还原目标目录。"));
        return;
    }

    backup::RestoreConfig config;
    config.backupDir = backupDir;
    config.restoreDir = restoreDir;
    config.overwriteExisting = overwriteCheckBox_->isChecked();

    if (backup::EncryptionArchive::isEncryptedPath(backupDir)) {
        config.encryptionPassword = promptPassword(this, QStringLiteral("输入解密密码"), false);
        if (config.encryptionPassword.isEmpty()) {
            return;
        }
    }

    appendLog(QStringLiteral("准备开始还原。"));
    progressBar_->setValue(0);
    tabWidget_->setCurrentIndex(2);
    backupManager_->startRestore(config);
    clearPassword(&config.encryptionPassword);
}

void MainWindow::handleTaskFinished(bool success, const QString &message)
{
    appendLog(message);
    if (success) {
        QMessageBox::information(this, QStringLiteral("完成"), message);
    } else {
        QMessageBox::critical(this, QStringLiteral("失败"), message);
    }
}

void MainWindow::setBusy(bool busy)
{
    tabWidget_->setEnabled(!busy);
}

void MainWindow::appendLog(const QString &message)
{
    if (logText_ != nullptr) {
        logText_->append(message);
    }
}
