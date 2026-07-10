# Aegis 类图规划

这份规划基于 `code` 目录当前代码结构，目标不是把所有类型都塞进一张图，而是把**系统里真正承担职责和交互关系的类**画清楚。

## 1. 类图应该分成哪几层

建议把类图拆成 3 张：

1. 总类图
2. 核心业务类图
3. 算法与数据对象类图

如果篇幅有限，至少保留前两张。

---

## 2. 总类图该画什么

这一张图只画最关键的运行时骨架：

- `MainWindow`
- `PipelineIndicator`
- `BackupManager`
- `BackupEngine`
- `FileScanner`
- `BackupManifest`
- `BackupArchive`
- `CompressionArchive`
- `EncryptionArchive`
- `WindowsLinkHelper`

### 总图关系建议

- `MainWindow` 依赖 `BackupManager`
- `MainWindow` 聚合/组合 `PipelineIndicator`
- `BackupManager` 依赖 `BackupEngine`
- `BackupEngine` 依赖 `FileScanner`
- `BackupEngine` 依赖 `BackupManifest`
- `BackupEngine` 依赖 `BackupArchive`
- `BackupEngine` 依赖 `CompressionArchive`
- `BackupEngine` 依赖 `EncryptionArchive`
- `BackupEngine` 依赖 `WindowsLinkHelper`

### 这一张图里不要画太多细节

- 不要把所有 `struct` 都画成独立大盒子
- 不要把所有枚举都展开成独立页面元素
- 不要把私有辅助函数画进去

---

## 3. 核心业务类图该画什么

这一张图重点画“任务如何被发起、如何异步运行、如何回调 UI”。

### 主要类

- `MainWindow`
- `BackupManager`
- `BackupEngine`
- `QThread`
- `PipelineIndicator`

### 主要成员与职责

#### `MainWindow`

职责：界面收集参数、切换页面、显示日志、启动备份/还原。

建议在类图中保留的成员：

- `backupManager_ : BackupManager*`
- `stackedWidget_ : QStackedWidget*`
- `primaryActionButton_ : QPushButton*`
- `backupPipeline_ : PipelineIndicator*`
- `restorePipeline_ : PipelineIndicator*`

建议保留的方法：

- `startBackup()`
- `startRestore()`
- `handleTaskFinished(bool, const QString &)`
- `handleProgressChanged(int)`
- `appendLog(const QString &)`
- `switchPage(int)`

#### `BackupManager`

职责：任务调度、线程封装、进度/日志信号转发。

建议保留的方法：

- `startBackup(const BackupConfig &)`
- `startRestore(const RestoreConfig &)`
- `isRunning() const`

建议保留的信号：

- `progressChanged(int)`
- `logMessage(const QString &)`
- `taskFinished(bool, const QString &)`
- `runningChanged(bool)`

#### `BackupEngine`

职责：真正执行备份和还原逻辑。

建议保留的方法：

- `backupDirectory(const BackupConfig &)`
- `restoreDirectory(const RestoreConfig &)`
- `setLogCallback(...)`
- `setProgressCallback(...)`

#### `PipelineIndicator`

职责：显示备份/还原阶段。

建议保留的方法：

- `setStages(const QStringList &)`
- `setDirection(Direction)`
- `setStage(int)`
- `reset()`

---

## 4. 算法与数据对象类图该画什么

这一张图最适合体现你项目的策略模式、值对象、枚举和清单结构。

### 4.1 策略层

#### 压缩

- `CompressionStrategy` 作为抽象基类
- `CompressionStrategyFactory`
- `CompressionArchive`
- `RleCompressionStrategy`
- `HuffmanCompressionStrategy`
- `DeflateCompressionStrategy`
- `Lz4CompressionStrategy`

#### 加密

- `EncryptionStrategy` 作为抽象基类
- `EncryptionStrategyFactory`
- `EncryptionArchive`
- `XChaCha20Poly1305IetfStrategy`

### 策略关系建议

- `CompressionStrategy` 是抽象类，`Rle/Huffman/Deflate/Lz4` 继承它
- `EncryptionStrategy` 是抽象类，`XChaCha20Poly1305IetfStrategy` 继承它
- `CompressionStrategyFactory` 依赖 `CompressionStrategy`
- `EncryptionStrategyFactory` 依赖 `EncryptionStrategy`
- `CompressionArchive` 组合 `CompressionStrategyFactory`
- `EncryptionArchive` 组合 `EncryptionStrategyFactory`

### 4.2 数据对象

这些类型更适合以“值对象”方式画在旁边，不必画得很大：

- `BackupConfig`
- `RestoreConfig`
- `FilterConfig`
- `OperationResult`
- `FileEntry`
- `DirectoryEntry`
- `LinkEntry`
- `HardLinkEntry`

### 数据对象关系建议

- `BackupConfig` 包含 `FilterConfig`
- `BackupEngine` 接收 `BackupConfig` / `RestoreConfig`
- `BackupManifest` 持有 `FileEntry` / `DirectoryEntry` / `LinkEntry` / `HardLinkEntry`
- `BackupManifest` 提供 `saveTo()` / `loadFrom()`

---

## 5. `BackupManifest` 怎么画

`BackupManifest` 很适合单独画成一个小模块。

### 建议画法

- 类名：`BackupManifest`
- 私有成员：
  - `sourcePath_ : QString`
  - `createdAt_ : QDateTime`
  - `files_ : QList<FileEntry>`
  - `directories_ : QList<DirectoryEntry>`
  - `links_ : QList<LinkEntry>`
  - `hardLinks_ : QList<HardLinkEntry>`
- 公共接口：
  - `setSourcePath()`
  - `addFile()`
  - `addDirectory()`
  - `addLink()`
  - `addHardLink()`
  - `saveTo()`
  - `loadFrom()`

### 关系建议

- `BackupManifest` 聚合多个 `FileEntry`
- `BackupManifest` 聚合多个 `DirectoryEntry`
- `BackupManifest` 聚合多个 `LinkEntry`
- `BackupManifest` 聚合多个 `HardLinkEntry`

---

## 6. `FileScanner` 怎么画

`FileScanner` 应该作为独立的核心工具类画出来。

### 建议画法

- `FileScanner`
- 私有属性：
  - `sourcePath_ : QString`
  - `sourceIsFile_ : bool`
  - `sourceIsLink_ : bool`
  - `sourceIsDirectoryLink_ : bool`
- 公共方法：
  - `scanFiles()`
  - `scanDirectories()`
  - `scanLinks()`
  - `relativePathFor()`
  - `normalizeRelativePath()`
  - `isSafeRelativePath()`
  - `isPathInside()`

### 关系建议

- `BackupEngine` 使用 `FileScanner`
- `FileScanner` 与 `FilterConfig` 有依赖关系

---

## 7. `WindowsLinkHelper` 怎么画

这类类图里它可以画成辅助工具类。

### 建议保留

- `handleCommandLine()`
- `createLinkWithElevation()`

### 关系建议

- `Main()` 调用 `WindowsLinkHelper`
- `BackupEngine` 在恢复符号链接时可能间接依赖它的权限能力

---

## 8. 你这套类图最合理的布局

推荐从左到右排：

### 左侧

- `MainWindow`
- `PipelineIndicator`

### 中间

- `BackupManager`
- `BackupEngine`

### 右侧

- `FileScanner`
- `BackupManifest`
- `BackupArchive`
- `CompressionArchive`
- `EncryptionArchive`
- `WindowsLinkHelper`

### 右下角补充

- `CompressionStrategy`
- `CompressionStrategyFactory`
- `EncryptionStrategy`
- `EncryptionStrategyFactory`
- 具体策略实现类

---

## 9. 哪些关系该用什么 UML 线

- `MainWindow` -> `BackupManager`：依赖
- `MainWindow` -> `PipelineIndicator`：组合或强聚合
- `BackupManager` -> `BackupEngine`：依赖
- `BackupEngine` -> `FileScanner`：依赖
- `BackupEngine` -> `BackupManifest`：依赖
- `BackupManifest` -> `FileEntry` 等：聚合
- `CompressionStrategy` -> 具体压缩类：继承
- `EncryptionStrategy` -> 具体加密类：继承
- `CompressionStrategyFactory` -> `CompressionStrategy`：依赖
- `EncryptionStrategyFactory` -> `EncryptionStrategy`：依赖

---

## 10. 这张类图里最值得强调的设计点

1. `BackupManager` 负责 UI 和引擎之间的异步隔离。
2. `BackupEngine` 是真正的业务核心，负责把“扫描、打包、压缩、加密、还原”串起来。
3. `CompressionStrategy` 和 `EncryptionStrategy` 是典型策略模式，适合在图里单独画一组。
4. `BackupManifest` 是备份结果的数据中心，和 `FileEntry`、`DirectoryEntry` 等值对象关系很紧。
5. `PipelineIndicator` 是纯 UI 组件，适合单独从界面层拉出来，不要混到核心层。
