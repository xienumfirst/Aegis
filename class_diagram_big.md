# Aegis 大类图草案

这是把整个项目收成**一张总览图**的成员级版本，适合你直接看主要类的函数、变量和关系。为了保证图还能读，我保留了核心类的公开接口、关键私有成员，以及配置/数据对象的字段。

```mermaid
classDiagram
    class MainWindow {
        -backupManager_ : backup::BackupManager*
        -stackedWidget_ : QStackedWidget*
        -backupNavButton_ : QPushButton*
        -restoreNavButton_ : QPushButton*
        -logNavButton_ : QPushButton*
        -primaryActionButton_ : QPushButton*
        -statusPillLabel_ : QLabel*
        -progressPercentLabel_ : QLabel*
        -backupSourceEdit_ : QLineEdit*
        -backupTargetEdit_ : QLineEdit*
        -backupOutputModeComboBox_ : QComboBox*
        -compressionAlgorithmComboBox_ : QComboBox*
        -encryptionAlgorithmComboBox_ : QComboBox*
        -extensionFilterEdit_ : QLineEdit*
        -nameFilterEdit_ : QLineEdit*
        -minSizeSpinBox_ : QSpinBox*
        -maxSizeSpinBox_ : QSpinBox*
        -backupSetEdit_ : QLineEdit*
        -restoreTargetEdit_ : QLineEdit*
        -overwriteCheckBox_ : QCheckBox*
        -logText_ : QTextEdit*
        -progressBar_ : QProgressBar*
        -backupPipeline_ : PipelineIndicator*
        -restorePipeline_ : PipelineIndicator*
        -activeTask_ : ActiveTask
        +MainWindow(QWidget *parent = nullptr)
        +~MainWindow()
        -selectBackupSourceFile()
        -selectBackupSourceDir()
        -selectBackupTargetDir()
        -selectBackupSetDir()
        -selectBackupPackageFile()
        -selectRestoreTargetDir()
        -startBackup()
        -startRestore()
        -handleTaskFinished(bool success, const QString &message)
        -createBackupPage() QWidget*
        -createRestorePage() QWidget*
        -createLogPage() QWidget*
        -createSidebar() QWidget*
        -createHeader() QWidget*
        -setBusy(bool busy)
        -appendLog(const QString &message)
        -switchPage(int index)
        -updateNavigation(int index)
        -handleProgressChanged(int percent)
        -updatePipelineFromLog(const QString &message)
        -updateStatusPill(ActiveTask task, bool success)
    }

    class PipelineIndicator {
        -stages_ : QStringList
        -direction_ : Direction
        -activeStage_ : int
        +Direction
        +PipelineIndicator(QWidget *parent = nullptr)
        +setStages(const QStringList &stages)
        +setDirection(Direction direction)
        +setStage(int stageIndex)
        +reset()
        #paintEvent(QPaintEvent *event)
        #minimumSizeHint() QSize
        -drawStageIcon(QPainter *painter, int iconIndex, const QRectF &rect, const QColor &color) const
    }

    class BackupManager {
        -workerThread_ : QThread*
        -Operation
        +BackupManager(QObject *parent = nullptr)
        +~BackupManager()
        +isRunning() const bool
        +startBackup(const BackupConfig &config)
        +startRestore(const RestoreConfig &config)
        -startTask(Operation operation, const BackupConfig &backupConfig, const RestoreConfig &restoreConfig)
        +progressChanged(int percent)
        +logMessage(const QString &message)
        +taskFinished(bool success, const QString &message)
        +runningChanged(bool running)
    }

    class BackupEngine {
        -logCallback_ : LogCallback
        -progressCallback_ : ProgressCallback
        -progressBase_ : int
        -progressSpan_ : int
        +LogCallback
        +ProgressCallback
        +ByteProgressCallback
        +setLogCallback(LogCallback callback)
        +setProgressCallback(ProgressCallback callback)
        +backupDirectory(const BackupConfig &config) OperationResult
        +restoreDirectory(const RestoreConfig &config) OperationResult
        -backupPackage(const BackupConfig &config) OperationResult
        -createBackupDir(const QString &targetRootDir, QString *errorMessage) const QString
        -createPackagePath(const QString &targetRootDir, const QString &baseName, const QString &extension, QString *errorMessage) const QString
        -hashFile(const QString &filePath, QString *errorMessage, const ByteProgressCallback &progressCallback) const QString
        -copyFileWithMetadata(const QString &sourcePath, const QString &targetPath, const QDateTime &lastModified, bool overwriteExisting, QString *errorMessage, const ByteProgressCallback &progressCallback) const bool
        -readLinkTarget(const QString &linkPath, QString *errorMessage) const QString
        -createLink(const LinkEntry &entry, const QString &restoreRootDir, bool overwriteExisting, QString *errorMessage) const bool
        -createHardLink(const HardLinkEntry &entry, const QString &restoreRootDir, bool overwriteExisting, QString *errorMessage) const bool
        -filesDirForBackup(const QString &backupDir) const QString
        -reportProgress(int processed, int total) const
        -reportProgressPercent(int percent) const
        -reportProgressBytes(quint64 processedBytes, quint64 totalBytes) const
        -writeLog(const QString &message) const
    }

    class FileScanner {
        -sourcePath_ : QString
        -sourceIsFile_ : bool
        -sourceIsLink_ : bool
        -sourceIsDirectoryLink_ : bool
        +FileScanner(const QString &sourcePath)
        +sourcePath() const QString
        +scanFiles(QString *errorMessage) const QStringList
        +scanFiles(const FilterConfig &filter, QString *errorMessage) const QStringList
        +scanDirectories(QString *errorMessage) const QStringList
        +scanLinks(QString *errorMessage) const QStringList
        +scanLinks(const FilterConfig &filter, QString *errorMessage) const QStringList
        +relativePathFor(const QString &absolutePath) const QString
        +normalizeRelativePath(const QString &relativePath) QString
        +isSafeRelativePath(const QString &relativePath) bool
        +isPathInside(const QString &parentPath, const QString &childPath) bool
        -acceptsFilter(const QFileInfo &fileInfo, const FilterConfig &filter) bool
    }

    class BackupManifest {
        -sourcePath_ : QString
        -createdAt_ : QDateTime
        -files_ : QList<FileEntry>
        -directories_ : QList<DirectoryEntry>
        -links_ : QList<LinkEntry>
        -hardLinks_ : QList<HardLinkEntry>
        +kFileName : const char*
        +BackupManifest()
        +setSourcePath(const QString &sourcePath)
        +addFile(const FileEntry &entry)
        +addDirectory(const DirectoryEntry &entry)
        +addLink(const LinkEntry &entry)
        +addHardLink(const HardLinkEntry &entry)
        +sourcePath() const QString
        +createdAt() const QDateTime
        +files() const QList<FileEntry>
        +directories() const QList<DirectoryEntry>
        +links() const QList<LinkEntry>
        +hardLinks() const QList<HardLinkEntry>
        +saveTo(const QString &filePath, QString *errorMessage) const bool
        +loadFrom(const QString &filePath, BackupManifest *manifest, QString *errorMessage) bool
    }

    class BackupArchive {
        +ProgressCallback
        +kExtension : const char*
        +isArchivePath(const QString &path) bool
        +createFromDirectory(const QString &sourceDir, const QString &archivePath, QString *errorMessage, ProgressCallback progressCallback) bool
        +extractToDirectory(const QString &archivePath, const QString &targetDir, QString *errorMessage, ProgressCallback progressCallback) bool
    }

    class CompressionArchive {
        +ProgressCallback
        +kExtension : const char*
        +isCompressedPath(const QString &path) bool
        +compressFile(const QString &sourcePath, const QString &targetPath, CompressionAlgorithm algorithm, QString *errorMessage, ProgressCallback progressCallback) bool
        +decompressFile(const QString &sourcePath, const QString &targetPath, QString *errorMessage, ProgressCallback progressCallback) bool
    }

    class EncryptionArchive {
        +ProgressCallback
        +kExtension : const char*
        +isEncryptedPath(const QString &path) bool
        +encryptFile(const QString &sourcePath, const QString &targetPath, const QByteArray &password, EncryptionAlgorithm algorithm, QString *errorMessage, ProgressCallback progressCallback) bool
        +decryptFile(const QString &sourcePath, const QString &targetPath, const QByteArray &password, QString *errorMessage, ProgressCallback progressCallback) bool
    }

    class WindowsLinkHelper {
        +handleCommandLine(const QStringList &arguments, int *exitCode) bool
        +createLinkWithElevation(const QString &linkPath, const QString &targetPath, bool targetIsDirectory, QString *errorMessage) bool
    }

    class BackupConfig {
        +sourcePath : QString
        +targetRootDir : QString
        +outputMode : OutputMode
        +compressionAlgorithm : CompressionAlgorithm
        +encryptionAlgorithm : EncryptionAlgorithm
        +encryptionPassword : QByteArray
        +filter : FilterConfig
    }

    class RestoreConfig {
        +backupDir : QString
        +restoreDir : QString
        +overwriteExisting : bool
        +encryptionPassword : QByteArray
    }

    class FilterConfig {
        +extensions : QStringList
        +nameKeyword : QString
        +minSizeBytes : qint64
        +maxSizeBytes : qint64
        +isEnabled() const bool
    }

    class OperationResult {
        +success : bool
        +message : QString
        +outputPath : QString
        +processedFiles : int
        +processedDirectories : int
        +processedLinks : int
        +processedHardLinks : int
        +skippedFiles : int
        +processedBytes : qint64
    }

    class FileEntry {
        +relativePath : QString
        +size : qint64
        +lastModified : QDateTime
        +sha256 : QString
    }

    class DirectoryEntry {
        +relativePath : QString
        +lastModified : QDateTime
    }

    class LinkEntry {
        +relativePath : QString
        +targetPath : QString
        +internalTargetRelativePath : QString
        +targetIsDirectory : bool
        +lastModified : QDateTime
    }

    class HardLinkEntry {
        +relativePath : QString
        +sourceRelativePath : QString
        +lastModified : QDateTime
    }

    class CompressionStrategy {
        <<abstract>>
        +algorithm() const CompressionAlgorithm
        +displayName() const QString
        +compress(const QByteArray &input, QString *errorMessage) const QByteArray
        +decompress(const QByteArray &input, QString *errorMessage) const QByteArray
        +decompress(const QByteArray &input, qsizetype originalSize, QString *errorMessage) const QByteArray
    }
    class RleCompressionStrategy {
        +algorithm() const CompressionAlgorithm
        +displayName() const QString
        +compress(const QByteArray &input, QString *errorMessage) const QByteArray
        +decompress(const QByteArray &input, QString *errorMessage) const QByteArray
    }
    class HuffmanCompressionStrategy {
        +algorithm() const CompressionAlgorithm
        +displayName() const QString
        +compress(const QByteArray &input, QString *errorMessage) const QByteArray
        +decompress(const QByteArray &input, QString *errorMessage) const QByteArray
    }
    class DeflateCompressionStrategy {
        +algorithm() const CompressionAlgorithm
        +displayName() const QString
        +compress(const QByteArray &input, QString *errorMessage) const QByteArray
        +decompress(const QByteArray &input, QString *errorMessage) const QByteArray
    }
    class Lz4CompressionStrategy {
        +algorithm() const CompressionAlgorithm
        +displayName() const QString
        +compress(const QByteArray &input, QString *errorMessage) const QByteArray
        +decompress(const QByteArray &input, QString *errorMessage) const QByteArray
    }
    class CompressionStrategyFactory {
        +supportedAlgorithms() QList<CompressionAlgorithm>
        +displayName(CompressionAlgorithm algorithm) QString
        +create(CompressionAlgorithm algorithm, QString *errorMessage) unique_ptr<CompressionStrategy>
    }

    class EncryptionStrategy {
        <<abstract>>
        +algorithm() const EncryptionAlgorithm
        +displayName() const QString
        +keyBytes() const qsizetype
        +nonceBytes() const qsizetype
        +macBytes() const qsizetype
        +encrypt(const QByteArray &plainText, const QByteArray &associatedData, const QByteArray &key, const QByteArray &nonce, QByteArray *cipherText, QString *errorMessage) const bool
        +decrypt(const QByteArray &cipherText, const QByteArray &associatedData, const QByteArray &key, const QByteArray &nonce, QByteArray *plainText, QString *errorMessage) const bool
    }
    class XChaCha20Poly1305IetfStrategy {
        +algorithm() const EncryptionAlgorithm
        +displayName() const QString
        +keyBytes() const qsizetype
        +nonceBytes() const qsizetype
        +macBytes() const qsizetype
        +encrypt(const QByteArray &plainText, const QByteArray &associatedData, const QByteArray &key, const QByteArray &nonce, QByteArray *cipherText, QString *errorMessage) const bool
        +decrypt(const QByteArray &cipherText, const QByteArray &associatedData, const QByteArray &key, const QByteArray &nonce, QByteArray *plainText, QString *errorMessage) const bool
    }
    class EncryptionStrategyFactory {
        +supportedAlgorithms() QList<EncryptionAlgorithm>
        +displayName(EncryptionAlgorithm algorithm) QString
        +create(EncryptionAlgorithm algorithm, QString *errorMessage) unique_ptr<EncryptionStrategy>
    }

    MainWindow --> BackupManager
    MainWindow *-- PipelineIndicator
    BackupManager --> BackupEngine
    BackupManager --> OperationResult
    BackupEngine --> FileScanner
    BackupEngine --> BackupManifest
    BackupEngine --> BackupArchive
    BackupEngine --> CompressionArchive
    BackupEngine --> EncryptionArchive
    BackupEngine --> WindowsLinkHelper
    BackupEngine --> BackupConfig
    BackupEngine --> RestoreConfig
    FileScanner --> FilterConfig
    BackupConfig *-- FilterConfig
    BackupManifest *-- FileEntry
    BackupManifest *-- DirectoryEntry
    BackupManifest *-- LinkEntry
    BackupManifest *-- HardLinkEntry
    CompressionStrategy <|-- RleCompressionStrategy
    CompressionStrategy <|-- HuffmanCompressionStrategy
    CompressionStrategy <|-- DeflateCompressionStrategy
    CompressionStrategy <|-- Lz4CompressionStrategy
    EncryptionStrategy <|-- XChaCha20Poly1305IetfStrategy
    CompressionStrategyFactory --> CompressionStrategy
    EncryptionStrategyFactory --> EncryptionStrategy
    CompressionArchive --> CompressionStrategyFactory
    EncryptionArchive --> EncryptionStrategyFactory
```

## 1. 这张总图的阅读顺序

建议从左到右看：

1. UI 层：`MainWindow`、`PipelineIndicator`
2. 调度层：`BackupManager`
3. 核心层：`BackupEngine`
4. 工具层：`FileScanner`、`BackupManifest`、`BackupArchive`、`CompressionArchive`、`EncryptionArchive`、`WindowsLinkHelper`
5. 数据与策略层：`BackupConfig`、`RestoreConfig`、`FilterConfig`、`FileEntry`、`DirectoryEntry`、`LinkEntry`、`HardLinkEntry`、`CompressionStrategy`、`EncryptionStrategy`
