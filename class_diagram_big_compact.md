# Aegis 成员级大类图

这是给 StarUML 生成用的紧凑版大图：保留核心类、关键字段和主要函数名，尽量避免签名过长导致生成超时。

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
        +MainWindow(parent)
        +~MainWindow()
        -selectBackupSourceFile()
        -selectBackupSourceDir()
        -selectBackupTargetDir()
        -selectBackupSetDir()
        -selectBackupPackageFile()
        -selectRestoreTargetDir()
        -startBackup()
        -startRestore()
        -handleTaskFinished(success, message)
        -createBackupPage()
        -createRestorePage()
        -createLogPage()
        -createSidebar()
        -createHeader()
        -setBusy(busy)
        -appendLog(message)
        -switchPage(index)
        -updateNavigation(index)
        -handleProgressChanged(percent)
        -updatePipelineFromLog(message)
        -updateStatusPill(task, success)
    }

    class PipelineIndicator {
        -stages_ : QStringList
        -direction_ : Direction
        -activeStage_ : int
        +PipelineIndicator(parent)
        +setStages(stages)
        +setDirection(direction)
        +setStage(stageIndex)
        +reset()
        #paintEvent(event)
        #minimumSizeHint()
        -drawStageIcon(painter, iconIndex, rect, color)
    }

    class BackupManager {
        -workerThread_ : QThread*
        +BackupManager(parent)
        +~BackupManager()
        +isRunning()
        +startBackup(config)
        +startRestore(config)
        -startTask(operation, backupConfig, restoreConfig)
        +progressChanged(percent)
        +logMessage(message)
        +taskFinished(success, message)
        +runningChanged(running)
    }

    class BackupEngine {
        -logCallback_ : LogCallback
        -progressCallback_ : ProgressCallback
        -progressBase_ : int
        -progressSpan_ : int
        +setLogCallback(callback)
        +setProgressCallback(callback)
        +backupDirectory(config)
        +restoreDirectory(config)
        -backupPackage(config)
        -createBackupDir(targetRootDir, errorMessage)
        -createPackagePath(targetRootDir, baseName, extension, errorMessage)
        -hashFile(filePath, errorMessage, progressCallback)
        -copyFileWithMetadata(sourcePath, targetPath, lastModified, overwriteExisting, errorMessage, progressCallback)
        -readLinkTarget(linkPath, errorMessage)
        -createLink(entry, restoreRootDir, overwriteExisting, errorMessage)
        -createHardLink(entry, restoreRootDir, overwriteExisting, errorMessage)
        -filesDirForBackup(backupDir)
        -reportProgress(processed, total)
        -reportProgressPercent(percent)
        -reportProgressBytes(processedBytes, totalBytes)
        -writeLog(message)
    }

    class FileScanner {
        -sourcePath_ : QString
        -sourceIsFile_ : bool
        -sourceIsLink_ : bool
        -sourceIsDirectoryLink_ : bool
        +FileScanner(sourcePath)
        +sourcePath()
        +scanFiles(errorMessage)
        +scanFiles(filter, errorMessage)
        +scanDirectories(errorMessage)
        +scanLinks(errorMessage)
        +scanLinks(filter, errorMessage)
        +relativePathFor(absolutePath)
        +normalizeRelativePath(relativePath)
        +isSafeRelativePath(relativePath)
        +isPathInside(parentPath, childPath)
    }

    class BackupManifest {
        -sourcePath_ : QString
        -createdAt_ : QDateTime
        -files_ : QList<FileEntry>
        -directories_ : QList<DirectoryEntry>
        -links_ : QList<LinkEntry>
        -hardLinks_ : QList<HardLinkEntry>
        +BackupManifest()
        +setSourcePath(sourcePath)
        +addFile(entry)
        +addDirectory(entry)
        +addLink(entry)
        +addHardLink(entry)
        +sourcePath()
        +createdAt()
        +files()
        +directories()
        +links()
        +hardLinks()
        +saveTo(filePath, errorMessage)
        +loadFrom(filePath, manifest, errorMessage)
    }

    class BackupArchive {
        +kExtension : const char*
        +isArchivePath(path)
        +createFromDirectory(sourceDir, archivePath, errorMessage, progressCallback)
        +extractToDirectory(archivePath, targetDir, errorMessage, progressCallback)
    }

    class CompressionArchive {
        +kExtension : const char*
        +isCompressedPath(path)
        +compressFile(sourcePath, targetPath, algorithm, errorMessage, progressCallback)
        +decompressFile(sourcePath, targetPath, errorMessage, progressCallback)
    }

    class EncryptionArchive {
        +kExtension : const char*
        +isEncryptedPath(path)
        +encryptFile(sourcePath, targetPath, password, algorithm, errorMessage, progressCallback)
        +decryptFile(sourcePath, targetPath, password, errorMessage, progressCallback)
    }

    class WindowsLinkHelper {
        +handleCommandLine(arguments, exitCode)
        +createLinkWithElevation(linkPath, targetPath, targetIsDirectory, errorMessage)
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
        +isEnabled()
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
        +algorithm()
        +displayName()
        +compress(input, errorMessage)
        +decompress(input, errorMessage)
        +decompress(input, originalSize, errorMessage)
    }

    class RleCompressionStrategy {
        +algorithm()
        +displayName()
        +compress(input, errorMessage)
        +decompress(input, errorMessage)
    }

    class HuffmanCompressionStrategy {
        +algorithm()
        +displayName()
        +compress(input, errorMessage)
        +decompress(input, errorMessage)
    }

    class DeflateCompressionStrategy {
        +algorithm()
        +displayName()
        +compress(input, errorMessage)
        +decompress(input, errorMessage)
    }

    class Lz4CompressionStrategy {
        +algorithm()
        +displayName()
        +compress(input, errorMessage)
        +decompress(input, errorMessage)
    }

    class CompressionStrategyFactory {
        +supportedAlgorithms()
        +displayName(algorithm)
        +create(algorithm, errorMessage)
    }

    class EncryptionStrategy {
        <<abstract>>
        +algorithm()
        +displayName()
        +keyBytes()
        +nonceBytes()
        +macBytes()
        +encrypt(plainText, associatedData, key, nonce, cipherText, errorMessage)
        +decrypt(cipherText, associatedData, key, nonce, plainText, errorMessage)
    }

    class XChaCha20Poly1305IetfStrategy {
        +algorithm()
        +displayName()
        +keyBytes()
        +nonceBytes()
        +macBytes()
        +encrypt(plainText, associatedData, key, nonce, cipherText, errorMessage)
        +decrypt(cipherText, associatedData, key, nonce, plainText, errorMessage)
    }

    class EncryptionStrategyFactory {
        +supportedAlgorithms()
        +displayName(algorithm)
        +create(algorithm, errorMessage)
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
