# Aegis 构件图草案

这份草案基于 `code` 目录当前代码结构整理，适合在 StarUML 中手工绘制构件图。

## 1. 推荐的构件分层

### 表现层

- `MainWindow`
- `PipelineIndicator`

### 服务层

- `BackupManager`

### 核心层

- `BackupEngine`
- `BackupManifest`
- `BackupArchive`
- `CompressionStrategy`
- `CompressionStrategyFactory`
- `CompressionArchive`
- `EncryptionStrategy`
- `EncryptionStrategyFactory`
- `EncryptionArchive`
- `FileScanner`
- `WindowsLinkHelper`

### 外部依赖

- Qt6::Core
- Qt6::Widgets
- libsodium
- lz4
- Windows API / 文件系统

## 2. 推荐的总构件图

系统边界：`Aegis`

建议从左到右画成四层：

1. 表现层
2. 服务层
3. 核心层
4. 外部依赖

### 主要依赖关系

- `MainWindow` 依赖 `BackupManager`
- `MainWindow` 依赖 `PipelineIndicator`
- `BackupManager` 依赖 `BackupEngine`
- `BackupEngine` 依赖 `FileScanner`
- `BackupEngine` 依赖 `BackupManifest`
- `BackupEngine` 依赖 `BackupArchive`
- `BackupEngine` 依赖 `CompressionArchive`
- `BackupEngine` 依赖 `EncryptionArchive`
- `BackupEngine` 依赖 `WindowsLinkHelper`
- `BackupArchive` 依赖 `Qt6::Core`
- `CompressionArchive` 依赖 `CompressionStrategyFactory`
- `CompressionArchive` 依赖 `CompressionStrategy`
- `CompressionArchive` 依赖 `lz4`
- `EncryptionArchive` 依赖 `EncryptionStrategyFactory`
- `EncryptionArchive` 依赖 `EncryptionStrategy`
- `EncryptionArchive` 依赖 `libsodium`
- `WindowsLinkHelper` 依赖 `Windows API / 文件系统`

## 3. 备份子系统构件图

这个子图可以单独画一张，展示备份执行路径。

构件：

- `BackupManager`
- `BackupEngine`
- `FileScanner`
- `BackupManifest`
- `BackupArchive`
- `CompressionArchive`
- `EncryptionArchive`

流程关系：

- `BackupManager` 调度 `BackupEngine`
- `BackupEngine` 调用 `FileScanner` 扫描源路径
- `BackupEngine` 调用 `BackupManifest` 记录清单
- `BackupEngine` 调用 `BackupArchive` 生成或解包 `.qbak`
- `BackupEngine` 调用 `CompressionArchive` 处理 `.qbakz`
- `BackupEngine` 调用 `EncryptionArchive` 处理 `.qbakze`

## 4. 还原子系统构件图

构件：

- `BackupManager`
- `BackupEngine`
- `BackupManifest`
- `BackupArchive`
- `CompressionArchive`
- `EncryptionArchive`
- `WindowsLinkHelper`

流程关系：

- `BackupManager` 调度 `BackupEngine`
- `BackupEngine` 读取 `BackupManifest`
- `BackupEngine` 调用 `BackupArchive` 解包
- `BackupEngine` 调用 `CompressionArchive` 解压
- `BackupEngine` 调用 `EncryptionArchive` 解密
- `BackupEngine` 调用 `WindowsLinkHelper` 处理需要提升权限的链接恢复

## 5. 算法策略构件图

这个图适合体现策略模式。

构件：

- `CompressionStrategy`
- `CompressionStrategyFactory`
- `CompressionArchive`
- `EncryptionStrategy`
- `EncryptionStrategyFactory`
- `EncryptionArchive`

建议标注：

- `CompressionStrategy` 的实现可以对应 `Rle`、`Huffman`、`Deflate`、`Lz4`
- `EncryptionStrategy` 当前对应 `XChaCha20Poly1305Ietf`
- `CompressionStrategyFactory` 负责按算法枚举创建策略对象
- `EncryptionStrategyFactory` 负责按算法枚举创建策略对象

## 6. 界面与核心耦合建议

如果你想让构件图更像课程报告，而不是纯代码依赖图，可以加接口标注：

- `MainWindow` 通过信号槽与 `BackupManager` 交互
- `BackupManager` 通过回调与 `BackupEngine` 的进度和日志输出连接
- `PipelineIndicator` 作为可视化子构件，显示备份 / 还原阶段进度

## 7. 与代码的对应关系

- `code/src/main.cpp`
- `code/src/gui/MainWindow.h`
- `code/src/gui/MainWindow.cpp`
- `code/src/gui/PipelineIndicator.h`
- `code/src/gui/PipelineIndicator.cpp`
- `code/src/service/BackupManager.h`
- `code/src/service/BackupManager.cpp`
- `code/src/core/BackupEngine.h`
- `code/src/core/BackupEngine.cpp`
- `code/src/core/FileScanner.h`
- `code/src/core/FileScanner.cpp`
- `code/src/core/BackupManifest.h`
- `code/src/core/BackupArchive.h`
- `code/src/core/CompressionStrategy.h`
- `code/src/core/EncryptionStrategy.h`
- `code/src/core/WindowsLinkHelper.h`

## 8. 最终建议

如果你要写课程报告，构件图建议至少画 2 张：

1. 总构件图：表现层 / 服务层 / 核心层 / 外部依赖
2. 核心子系统图：备份、还原、压缩、加密、扫描、权限处理
