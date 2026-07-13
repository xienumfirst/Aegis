# Aegis 系统设计说明书

> **版本**：v1.1
>
> **日期**：2026-07-13
>
> **适用代码**：当前 `code/` 目录中的 Aegis Windows 桌面备份系统

---

## 1. 开发环境和工具

### 1.1 开发环境

本项目在 64 位 Windows 桌面环境中开发和验证，构建目标为独立的 Qt Widgets 图形应用程序。

**（1）硬件平台：**

- x86-64 个人计算机；
- 支持本地磁盘和 NTFS 文件系统；
- 当前测试机器具备 AES-NI、PCLMUL 和 AVX，能够运行 AES-256-GCM 与 AEGIS-256；
- XChaCha20-Poly1305-IETF 不要求 AES 专用指令，可作为通用加密算法。

**（2）操作系统：**

- 开发和目标平台：Microsoft Windows 10/11 64 位；
- Windows 文件系统 API 用于硬链接、符号链接和路径属性；
- Windows UAC 用于按需提升符号链接恢复权限；
- Windows `ReadDirectoryChangesW` 用于实时备份目录监听。

**（3）编译环境：**

| 项目      | 当前配置                  |
| --------- | ------------------------- |
| 编程语言  | C++17、C                  |
| 编译器    | MinGW-w64 GCC 13.1.0      |
| Qt 工具链 | Qt 6.11.1 `mingw_64`      |
| CMake     | 3.31.1，项目最低要求 3.16 |
| 构建器    | Ninja                     |
| 构建类型  | Debug，支持 Release 配置  |
| 字符集    | UTF-8 输入与执行字符集    |

**（4）IDE：**

- Visual Studio Code；
- CMake Tools 用于配置、构建、运行和测试；
- C/C++ 扩展读取 `compile_commands.json` 提供 IntelliSense；
- PlantUML 与 Mermaid 用于 UML、构件图、时序图和状态图；
- Git 用于版本管理。

**（5）测试工具：**

- Qt Test 作为单元测试和集成测试框架；
- CTest 统一发现并执行 15 个测试目标；
- Windows 文件系统临时目录用于隔离测试数据；
- GUI、UAC、系统托盘和真实链接权限使用人工测试补充验证。

### 1.2 依赖库

| 依赖           | 版本或来源                     | 集成方式             | 用途                                                               |
| -------------- | ------------------------------ | -------------------- | ------------------------------------------------------------------ |
| Qt Core        | Qt 6.11.1                      | CMake `Qt6::Core`    | 文件、目录、JSON、日期时间、哈希、线程、定时器和事件循环           |
| Qt Widgets     | Qt 6.11.1                      | CMake `Qt6::Widgets` | 主窗口、页面、输入控件、对话框、托盘和主题                         |
| Qt Test        | Qt 6.11.1                      | CMake `Qt6::Test`    | 自动化测试                                                         |
| libsodium      | `third_party/libsodium_stable` | 源码编译为静态库     | Argon2id、随机数、XChaCha20、AES-256-GCM、AEGIS-256 和敏感内存清理 |
| LZ4            | 1.10.0                         | `lz4.c` 编译为静态库 | LZ4 压缩与解压                                                     |
| Qt `qCompress` | Qt Core 内置接口               | 直接调用             | Deflate 压缩与解压                                                 |
| Win32 API      | Windows SDK                    | 系统库               | 链接、目录监听、UAC、错误信息和进程控制                            |
| `shell32`      | Windows 系统库                 | CMake 链接           | `ShellExecuteExW` 和 `runas`                                       |
| `advapi32`     | Windows 系统库                 | libsodium 链接       | Windows 密码学和系统服务支持                                       |

`backup_core`、LZ4 和 libsodium 在构建时静态链接；Qt 运行库由 `windeployqt` 部署到应用目录。当前项目不依赖数据库、Web 服务器或网络服务。

## 2. 总体设计

### 2.1 系统结构设计

Aegis 采用分层与组件化结构，将用户界面、任务生命周期、核心业务和 Windows 平台操作分离。依赖方向为：

```text
GUI 表示层
    -> 应用服务层
    -> 核心业务层
    -> Qt Core、Windows API、LZ4、libsodium
```

核心层不依赖 Qt Widgets；GUI 不直接读写备份档案；自动服务不自行实现文件复制、压缩和加密。

#### 2.1.1 顶层系统结构

##### 2.1.1.1 构件图

![Aegis 数据备份系统总体构件图](out/charts/component/component.png)

##### 2.1.1.2 构件图描述

顶层构件图将系统划分为表示层、应用服务层、核心业务层和外部运行环境。

| 构件             | 主要职责                                         | 对外接口                                           | 依赖                                      |
| ---------------- | ------------------------------------------------ | -------------------------------------------------- | ----------------------------------------- |
| 桌面外壳         | 手动备份恢复、日志、进度、页面导航、对话框和托盘 | Qt 信号槽、用户事件                                | `BackupManager`、`AutomaticBackupService` |
| 自动任务页面     | 定时与实时任务的新增、编辑、启停、删除和立即运行 | 自动服务公开方法                                   | `AutomaticBackupService`                  |
| 备份任务管理器   | 创建工作线程并串行执行一个核心任务               | `startBackup`、`startRestore`、结果信号            | `BackupEngine`、`QThread`                 |
| 自动备份服务     | 调度、监听、队列、去重、重试和状态管理           | 任务管理 API、任务状态信号                         | 自动任务基础设施、`BackupManager`         |
| 自动任务基础设施 | JSON 配置、目录监听和版本保留                    | 文件和监听接口                                     | Windows 文件系统                          |
| 备份恢复引擎     | 编排扫描、备份、档案转换和恢复                   | `BackupConfig`、`RestoreConfig`、`OperationResult` | 扫描、清单、档案和平台适配器              |
| 扫描与清单组件   | 扫描、筛选、元数据保存、加载和校验               | 文件列表、清单条目                                 | Qt 文件和 JSON                            |
| 档案处理组件     | qbak、qbakz、qbakze 双向转换                     | 静态档案 API                                       | LZ4、libsodium                            |
| Windows 适配器   | 路径安全、链接操作和按需 UAC                     | 平台辅助接口                                       | Windows API                               |

顶层设计的关键约束如下：

1. 手动任务和自动任务统一经过 `BackupManager`，避免形成两套备份实现。
2. 同一时刻只有一个核心工作线程，自动任务通过队列等待。
3. 自动任务配置和备份输出分别保存，配置文件不包含加密密码。
4. 外部库只由对应的档案策略或平台模块访问，不向 GUI 暴露底层 C API。

#### 2.1.2 核心备份子系统结构

##### 2.1.2.1 构件图

![Aegis 备份核心构件详图](out/charts/component-core/component-core.png)

##### 2.1.2.2 构件图描述

核心子系统围绕标准目录备份集组织数据。无论最终输出为何种格式，`BackupEngine` 都先生成包含文件数据和清单的目录备份，再按输出模式继续转换：

```text
目录备份集 <-> qbak <-> qbakz <-> qbakze
```

| 转换                 | 负责构件                                        | 设计说明                                     |
| -------------------- | ----------------------------------------------- | -------------------------------------------- |
| 源文件到目录备份集   | `BackupEngine`、`FileScanner`、`BackupManifest` | 扫描、筛选、复制、哈希和记录链接             |
| 目录备份集到 qbak    | `BackupArchive`                                 | 自定义二进制打包，不压缩、不加密             |
| qbak 到 qbakz        | `CompressionArchive`                            | 4 MiB 分块、策略压缩、Raw 回退和整体 SHA-256 |
| qbakz 到 qbakze      | `EncryptionArchive`                             | Argon2id、1 MiB 分块和 AEAD 认证             |
| 目录备份集到恢复目录 | `BackupEngine`、Windows 适配器                  | 预检、普通文件、硬链接和符号链接恢复         |

恢复时按相反顺序逐级转换。每个档案组件只负责相邻格式，避免 `BackupEngine` 直接处理二进制格式细节。

### 2.2 数据与存储设计

系统使用三类持久化数据：备份清单、自动任务配置和备份档案。

| 数据              | 保存位置                            | 原子性           | 作用                                       |
| ----------------- | ----------------------------------- | ---------------- | ------------------------------------------ |
| `manifest.json`   | 每个目录备份集根目录                | `QSaveFile`      | 描述文件、目录、符号链接、硬链接和 SHA-256 |
| `automation.json` | `QStandardPaths::AppConfigLocation` | `QSaveFile`      | 保存定时和实时任务定义、状态和重试信息     |
| qbak              | 用户目标目录                        | `QSaveFile`      | 单文件未压缩档案                           |
| qbakz             | 用户目标目录                        | `QSaveFile`      | 分块压缩档案                               |
| qbakze            | 用户目标目录                        | `QSaveFile`      | 分块认证加密档案                           |
| 自动任务版本      | `<target>/AegisAuto/<taskId>/`      | 每个版本独立提交 | 由保留策略按任务清理                       |

临时打包目录和中间 qbak/qbakz 使用 `QTemporaryDir`。正常结束时自动清理，异常退出可能留下临时文件，因此大任务需要为系统临时磁盘预留空间。

### 2.3 接口设计

#### 2.3.1 核心接口

| 接口                                 | 输入                         | 输出              | 作用                     |
| ------------------------------------ | ---------------------------- | ----------------- | ------------------------ |
| `BackupEngine::backupDirectory`      | `BackupConfig`               | `OperationResult` | 根据输出模式执行完整备份 |
| `BackupEngine::restoreDirectory`     | `RestoreConfig`              | `OperationResult` | 识别备份类型并恢复       |
| `BackupArchive::createFromDirectory` | 目录、qbak 路径、回调        | `bool`、错误文本  | 创建 qbak                |
| `BackupArchive::extractToDirectory`  | qbak、目标目录、回调         | `bool`、错误文本  | 解包 qbak                |
| `CompressionArchive::compressFile`   | 输入、输出、算法、回调       | `bool`、错误文本  | 创建 qbakz               |
| `CompressionArchive::decompressFile` | qbakz、输出、回调            | `bool`、错误文本  | 解压 qbakz               |
| `EncryptionArchive::encryptFile`     | 输入、输出、密码、算法、回调 | `bool`、错误文本  | 创建 qbakze              |
| `EncryptionArchive::decryptFile`     | qbakze、输出、密码、回调     | `bool`、错误文本  | 解密 qbakze              |

#### 2.3.2 服务接口

| 接口                                        | 作用                                     |
| ------------------------------------------- | ---------------------------------------- |
| `BackupManager::startBackup`                | 在线程中启动备份，可附加自动任务保留选项 |
| `BackupManager::startRestore`               | 在线程中启动恢复                         |
| `AutomaticBackupService::saveScheduledTask` | 验证并原子保存定时任务                   |
| `AutomaticBackupService::saveRealtimeTask`  | 验证并原子保存实时任务                   |
| `runScheduledNow`、`runRealtimeNow`         | 手动触发已保存自动任务                   |
| `DirectoryChangeMonitor::start/stop`        | 创建或停止 Windows 目录监听线程          |

#### 2.3.3 信号和回调

`BackupEngine` 使用标准函数回调，保持核心层不依赖 QObject：

```text
LogCallback(message)
ProgressCallback(percent)
ByteProgressCallback(processedBytes, totalBytes)
```

`BackupManager` 将回调转换为 Qt 信号：

```text
progressChanged(requestId, percent)
logMessage(requestId, message)
taskFinished(requestId, success, message, outputPath, warning)
runningChanged(running)
```

请求 ID 用于区分手动与自动任务，并防止陈旧信号更新错误任务。

### 2.4 安全性与可靠性设计

| 设计点     | 实现方案                                                             |
| ---------- | -------------------------------------------------------------------- |
| 路径安全   | 拒绝绝对路径、空路径、`.`、`..` 和恢复根目录逃逸；检查父目录重解析点 |
| 文件完整性 | 清单保存 SHA-256，恢复前后进行验证                                   |
| 压缩完整性 | qbakz 保存原始大小、块边界和整体 SHA-256                             |
| 加密完整性 | qbakze 使用 AEAD 认证头部、密文、块索引和结束标记                    |
| 原子写入   | 配置、清单、档案和恢复文件使用 `QSaveFile` 或临时提交                |
| 密钥安全   | Argon2id 派生，密码和密钥使用后清零，不写入自动任务配置              |
| KDF 防滥用 | 解密端在派生前限制并验证 `opsLimit` 与 `memLimit`                    |
| 最小权限   | 主程序默认 `asInvoker`，仅符号链接权限不足时调用 `runas`             |
| 并发控制   | `BackupManager` 仅维护一个工作线程，自动任务排队和去重               |

### 2.5 用户界面总体设计

主窗口由左侧导航和右侧 `QStackedWidget` 组成：

```text
MainWindow
├── 文件备份
├── 备份恢复
├── 日志
└── 自动备份
    ├── 定时任务
    └── 实时任务
```

界面使用深色数据工具风格。青绿色表示主操作和完成状态，琥珀色表示加密选项，红色表示错误和删除任务。页面使用滚动区域适配屏幕高度，备份和恢复分别维护进度，关闭主窗口后可继续在系统托盘运行。

## 3. 静态建模

本章描述系统的静态对象结构。由于系统类较多，按照数据模型、核心引擎、压缩、加密、基础服务、自动服务和 GUI 七个逻辑子系统绘制类图。

图中实心菱形表示组合，空心菱形表示聚合，空心三角实线表示继承，普通箭头表示关联，虚线箭头表示依赖。重要关联的基数在图中标记为 `0..1`、`1` 或其他范围。

### 3.1 系统对象模型

#### 3.1.1 共享数据模型

![Aegis 共享数据模型类图](out/charts/class-data-model/class-data-model.png)

该图展示配置、清单条目、操作结果和自动任务数据。`BackupConfig` 组合一个 `FilterConfig`；定时和实时任务分别组合一个备份配置。数据对象在 GUI、服务和核心层之间按值传递，不持有业务服务对象。

#### 3.1.2 核心备份对象模型

![Aegis 核心备份引擎类图](out/charts/class-core-engine/class-core-engine.png)

`BackupEngine` 创建并使用 `FileScanner`，构建或加载 `BackupManifest`，并依赖档案和 Windows 辅助类。`BackupEngineProgressRangeGuard` 与引擎形成临时 RAII 关系，用于保存和恢复阶段进度范围。

#### 3.1.3 打包与压缩对象模型

![Aegis 打包与压缩策略类图](out/charts/class-compression/class-compression.png)

四个具体压缩策略继承 `CompressionStrategy`，工厂返回单个策略实例。`CompressionArchive` 依赖工厂但不依赖具体类，LZ4 策略是唯一直接依赖 LZ4 C 库的实现。

#### 3.1.4 加密对象模型

![Aegis 加密策略与加密档案类图](out/charts/class-encryption/class-encryption.png)

XChaCha20、AES-256-GCM 和 AEGIS-256 策略继承统一接口。`EncryptionArchive` 通过工厂获得策略，使用 `SecureByteArray` 管理派生密钥，并使用 `EncryptedHeader` 表达已解析头部。

#### 3.1.5 基础服务对象模型

![Aegis 基础服务类图](out/charts/class-services/class-services.png)

`BackupManager` 和 `DirectoryChangeMonitor` 继承 `QObject`，各自最多组合一个 `QThread`。`SingleInstanceGuard` 组合一个 `QLockFile`。配置存储和保留管理器不保存业务对象指针，保持独立职责。

#### 3.1.6 自动备份服务对象模型

![Aegis 自动备份服务类图](out/charts/class-automatic-service/class-automatic-service.png)

自动服务拥有任务列表、运行时状态、待执行队列、监听器和定时器。`PendingJob` 与 `RealtimeWatchState` 是实现内部结构，不作为公共 API 暴露。

#### 3.1.7 GUI 对象模型

![Aegis GUI 类图](out/charts/class-gui/class-gui.png)

`MainWindow` 聚合服务对象并拥有页面控件；`AutomationPage` 只通过自动服务管理任务；`PipelineIndicator` 负责绘制状态，不直接控制任务。文件对话框和主题颜色通过无状态辅助接口提供。

### 3.2 类（对象）描述

#### 3.2.1 BackupEngine 类

##### 3.2.1.1 类描述

`BackupEngine` 是核心业务门面和编排器。对象在每个工作线程中临时创建，生命周期覆盖单次备份或恢复，任务结束后销毁。它不跨线程共享，也不持有 GUI 对象。

约束：

- 公开任务方法在同一实例上按顺序调用；
- 输入路径必须满足源、目标和安全约束；
- 回调可以为空；
- 密码只用于当前任务，不持久化；
- 成功结果必须包含有效输出路径。

##### 3.2.1.2 属性描述

| 属性                | 类型               | 说明与约束                        |
| ------------------- | ------------------ | --------------------------------- |
| `logCallback_`      | `LogCallback`      | 可选日志回调，任务线程中调用      |
| `progressCallback_` | `ProgressCallback` | 可选百分比回调，输出范围 0 至 100 |
| `progressBase_`     | `int`              | 当前阶段在总进度中的起点，默认 0  |
| `progressSpan_`     | `int`              | 当前阶段占总进度的跨度，默认 100  |

##### 3.2.1.3 方法描述

| 方法                   | 返回类型          | 参数                                       | 用途、前置条件和后置条件                                                             | 验证用例                                                |
| ---------------------- | ----------------- | ------------------------------------------ | ------------------------------------------------------------------------------------ | ------------------------------------------------------- |
| `backupDirectory`      | `OperationResult` | `BackupConfig`                             | 前置：源有效、目标可创建。根据输出模式执行目录或档案备份。后置：成功时提交有效备份集 | `backup_engine_directory_tests`、`backup_package_tests` |
| `restoreDirectory`     | `OperationResult` | `RestoreConfig`                            | 前置：备份集可读。识别格式、预检并恢复。后置：成功文件均通过校验                     | `backup_restore_behavior_tests`                         |
| `backupPackage`        | `OperationResult` | `BackupConfig`                             | 私有；生成临时目录备份并按 qbak、qbakz、qbakze 流水线处理                            | `backup_package_tests`                                  |
| `hashFile`             | `QString`         | 路径、错误、字节进度                       | 分块计算 SHA-256；读取失败返回空字符串和错误                                         | 目录及恢复测试                                          |
| `copyFileWithMetadata` | `bool`            | 源、目标、时间、覆盖、期望哈希、错误、进度 | 临时写入、校验、提交并恢复修改时间                                                   | `backup_restore_behavior_tests`                         |
| `createLink`           | `bool`            | `LinkEntry`、恢复根、覆盖、错误            | 映射内部目标或保留外部目标；权限不足时请求 helper                                    | 链接恢复测试及人工 UAC 测试                             |
| `createHardLink`       | `bool`            | `HardLinkEntry`、恢复根、覆盖、错误        | 验证源后调用 `CreateHardLinkW`                                                       | 硬链接恢复测试                                          |
| `reportProgressBytes`  | `void`            | 已处理字节、总字节                         | 把字节进度映射到当前范围，保证输出不超出阶段                                         | 进度测试                                                |

#### 3.2.2 FileScanner 类

##### 3.2.2.1 类描述

`FileScanner` 表示一个固定备份源的扫描上下文。构造后保存规范化源路径及源类型，提供普通文件、目录和符号链接的分离扫描。对象仅在单次备份扫描期间存在。

##### 3.2.2.2 属性描述

| 属性                     | 类型      | 说明                       |
| ------------------------ | --------- | -------------------------- |
| `sourcePath_`            | `QString` | 备份源绝对路径             |
| `sourceIsFile_`          | `bool`    | 源是否为普通单文件         |
| `sourceIsLink_`          | `bool`    | 源是否为文件系统符号链接   |
| `sourceIsDirectoryLink_` | `bool`    | 源是否为指向目录的符号链接 |

##### 3.2.2.3 方法描述

| 方法                    | 返回类型      | 说明、前置和后置条件                                 | 验证用例             |
| ----------------------- | ------------- | ---------------------------------------------------- | -------------------- |
| `scanFiles`             | `QStringList` | 返回普通文件绝对路径；可选应用 `FilterConfig`        | `file_scanner_tests` |
| `scanDirectories`       | `QStringList` | 返回目录条目；未筛选时支持真实空目录                 | `file_scanner_tests` |
| `scanLinks`             | `QStringList` | 返回文件和目录符号链接，不把 `.lnk` 当成符号链接     | 链接扫描测试         |
| `relativePathFor`       | `QString`     | 将条目转换为相对源根的安全路径                       | 路径测试             |
| `normalizeRelativePath` | `QString`     | 清理分隔符和点路径                                   | 路径测试             |
| `isSafeRelativePath`    | `bool`        | 拒绝绝对、空、`.` 和越级路径                         | 安全路径测试         |
| `isPathInside`          | `bool`        | 判断候选路径是否位于父路径内部，Windows 下忽略大小写 | 递归目标测试         |

#### 3.2.3 BackupManifest 类

##### 3.2.3.1 类描述

`BackupManifest` 是标准目录备份集的元数据聚合对象。创建时记录时间，备份期间逐步添加条目，完成后写入 JSON；恢复时由静态方法加载并校验格式。

##### 3.2.3.2 属性描述

| 属性           | 类型                    | 说明                           |
| -------------- | ----------------------- | ------------------------------ |
| `sourcePath_`  | `QString`               | 创建备份时的原始源路径         |
| `createdAt_`   | `QDateTime`             | 清单创建时间                   |
| `files_`       | `QList<FileEntry>`      | 普通文件条目，路径应唯一且安全 |
| `directories_` | `QList<DirectoryEntry>` | 目录条目                       |
| `links_`       | `QList<LinkEntry>`      | 符号链接条目                   |
| `hardLinks_`   | `QList<HardLinkEntry>`  | 硬链接关系                     |

##### 3.2.3.3 方法描述

| 方法                                       | 返回类型 | 说明                                          | 验证用例                |
| ------------------------------------------ | -------- | --------------------------------------------- | ----------------------- |
| `addFile/addDirectory/addLink/addHardLink` | `void`   | 添加对应条目，调用方负责扫描与去重            |
| `saveTo`                                   | `bool`   | 使用 `QSaveFile` 写入 `Aegis.Manifest` 版本 1 | `backup_manifest_tests` |
| `loadFrom`                                 | `bool`   | 检查 JSON、格式名、版本和字段并输出清单对象   | `backup_manifest_tests` |
| `files/directories/links/hardLinks`        | 常量引用 | 只读返回条目集合，避免恢复阶段修改清单        | 清单往返测试            |

#### 3.2.4 打包与压缩类组

##### 3.2.4.1 类描述

| 类                           | 作用                            | 生命周期与约束                             |
| ---------------------------- | ------------------------------- | ------------------------------------------ |
| `BackupArchive`              | 目录备份集与 qbak 的双向转换    | 无状态静态工具；解析端限制条目和路径       |
| `CompressionArchive`         | qbak 与 qbakz V2 的双向转换     | 无状态静态工具；默认块 4 MiB，最大块受限   |
| `CompressionStrategy`        | 单块压缩算法抽象                | 每次档案操作创建一个策略实例               |
| `CompressionStrategyFactory` | 列出、命名和创建压缩策略        | 无状态工厂；算法无效时返回空和错误         |
| 四个具体策略                 | RLE、Huffman、Deflate、LZ4 实现 | 位于 `.cpp` 匿名命名空间，不暴露公共头文件 |

##### 3.2.4.2 属性描述

| 类                   | 属性                               | 类型          | 说明                     |
| -------------------- | ---------------------------------- | ------------- | ------------------------ |
| `BackupArchive`      | `kExtension`                       | `const char*` | 固定为 `qbak`            |
| `CompressionArchive` | `kExtension`                       | `const char*` | 固定为 `qbakz`           |
| `CompressionArchive` | `kDefaultBlockSize`                | `quint32`     | 4 MiB                    |
| `HuffmanNode`        | `frequency/symbol/left/right`      | 整数          | 霍夫曼树节点及子节点索引 |
| `HuffmanQueueItem`   | `frequency/nodeIndex/lowestSymbol` | 整数          | 优先队列稳定排序数据     |

##### 3.2.4.3 方法描述

| 方法                                 | 返回类型     | 参数与作用                    | 前置/后置条件                          | 验证用例                     |
| ------------------------------------ | ------------ | ----------------------------- | -------------------------------------- | ---------------------------- |
| `createFromDirectory`                | `bool`       | 源目录、qbak、错误、进度      | 源必须为有效目录；成功后 qbak 完整提交 | `backup_package_tests`       |
| `extractToDirectory`                 | `bool`       | qbak、目标目录、错误、进度    | 头和条目必须有效；拒绝危险路径         | 包损坏与路径测试             |
| `compressFile`                       | `bool`       | qbak、qbakz、算法、错误、进度 | 逐块压缩；无收益时写 Raw；成功后提交   | `compression_archive_tests`  |
| `decompressFile`                     | `bool`       | qbakz、qbak、错误、进度       | 校验块、总大小和整体 SHA-256           | `compression_archive_tests`  |
| `CompressionStrategy::compress`      | `QByteArray` | 单块输入                      | 失败时返回空并设置错误                 | `compression_strategy_tests` |
| `CompressionStrategy::decompress`    | `QByteArray` | 存储块、可选原始大小          | 输出必须与预期大小一致                 | `compression_strategy_tests` |
| `CompressionStrategyFactory::create` | `unique_ptr` | 算法枚举                      | 只创建支持的策略                       | 工厂测试                     |

#### 3.2.5 加密类组

##### 3.2.5.1 类描述

| 类                          | 作用                       | 生命周期与约束                       |
| --------------------------- | -------------------------- | ------------------------------------ |
| `EncryptionArchive`         | qbakz 与 qbakze 的双向转换 | 静态工具；单次操作内部派生并清理密钥 |
| `EncryptionStrategy`        | AEAD 算法抽象              | 定义密钥、nonce、MAC 和加解密接口    |
| `EncryptionStrategyFactory` | 检测能力并创建策略         | AES 与 AEGIS 需运行时 CPU 能力       |
| `SecureByteArray`           | 敏感字节 RAII 包装         | 禁止复制；析构时清零                 |
| `EncryptedHeader`           | 已解析加密文件头           | 仅存在于档案操作期间                 |

##### 3.2.5.2 属性描述

| 类                  | 属性                   | 类型          | 说明与约束                            |
| ------------------- | ---------------------- | ------------- | ------------------------------------- |
| `EncryptionArchive` | `kExtension`           | `const char*` | 固定为 `qbakze`                       |
| `SecureByteArray`   | `bytes_`               | `QByteArray`  | 保存派生密钥，离开作用域清零          |
| `EncryptedHeader`   | `version`              | `quint32`     | 当前必须为 1                          |
| `EncryptedHeader`   | `rawAlgorithm`         | `quint8`      | 加密算法标识                          |
| `EncryptedHeader`   | `rawKdfAlgorithm`      | `quint8`      | 当前必须为 Argon2id 标识              |
| `EncryptedHeader`   | `opsLimit/memLimit`    | `quint64`     | 解密前必须等于项目固定交互参数        |
| `EncryptedHeader`   | `totalBytes/chunkSize` | 整数          | 明文总大小和块大小，块大小最大 1 MiB  |
| `EncryptedHeader`   | `salt/nonce/bytes`     | `QByteArray`  | 随机盐、基础 nonce 和认证头部原始字节 |

##### 3.2.5.3 方法描述

| 方法                          | 返回类型 | 作用                              | 前置/后置条件                         | 验证用例                     |
| ----------------------------- | -------- | --------------------------------- | ------------------------------------- | ---------------------------- |
| `encryptFile`                 | `bool`   | Argon2id 派生并按 1 MiB 执行 AEAD | 密码非空、算法可用；成功提交 qbakze   | `encryption_strategy_tests`  |
| `decryptFile`                 | `bool`   | 验证头部、派生密钥、逐块认证解密  | 参数在 KDF 前受限；认证失败不提交明文 | 损坏、截断和错误密码测试     |
| `EncryptionStrategy::encrypt` | `bool`   | 加密单个明文块和 AAD              | key 与 nonce 大小必须符合策略         | 三算法往返测试               |
| `EncryptionStrategy::decrypt` | `bool`   | 验证并解密单个密文块              | 认证失败返回 false                    | 篡改检测测试                 |
| `supportedAlgorithms`         | `QList`  | 返回当前机器可用算法              | XChaCha 始终作为通用策略              | `libsodium_capability_tests` |
| `SecureByteArray::clear`      | `void`   | 使用安全清零后释放字节            | 调用后大小为 0                        | 密钥清理代码审查与测试       |

#### 3.2.6 BackupManager 类

##### 3.2.6.1 类描述

`BackupManager` 是服务层异步执行器，继承 `QObject`。对象由 `MainWindow` 创建并在应用生命周期内存在，任一时刻最多拥有一个工作线程。

##### 3.2.6.2 属性描述

| 属性            | 类型       | 说明                                       |
| --------------- | ---------- | ------------------------------------------ |
| `workerThread_` | `QThread*` | 空表示空闲，非空表示任务运行或线程尚未结束 |

##### 3.2.6.3 方法描述

| 方法           | 返回类型 | 说明                       | 前置/后置条件                          | 验证用例               |
| -------------- | -------- | -------------------------- | -------------------------------------- | ---------------------- |
| `isRunning`    | `bool`   | 判断是否有活动工作线程     | 无副作用                               | `backup_manager_tests` |
| `startBackup`  | `bool`   | 复制配置并在线程中运行备份 | 忙时返回 false；结束后清密码并发信号   | `backup_manager_tests` |
| `startRestore` | `bool`   | 在线程中运行恢复           | 忙时返回 false                         | `backup_manager_tests` |
| `startTask`    | `bool`   | 私有统一执行入口           | 创建线程、注册回调、版本清理和资源释放 | 管理器集成测试         |

#### 3.2.7 AutomaticBackupService 类

##### 3.2.7.1 类描述

`AutomaticBackupService` 是自动任务状态机、队列和协调器。对象由主窗口创建，应用启动后加载配置并启动定时器，显式退出时停止监听和等待任务。

##### 3.2.7.2 属性描述

| 属性                  | 类型                                  | 说明与约束                     |
| --------------------- | ------------------------------------- | ------------------------------ |
| `backupManager_`      | `BackupManager*`                      | 非拥有指针，提交最终备份任务   |
| `configStore_`        | `AutomationConfigStore`               | 自动任务配置仓储               |
| `scheduledTasks_`     | `QList<ScheduledBackupTask>`          | 已保存定时任务，ID 唯一        |
| `realtimeTasks_`      | `QList<RealtimeBackupTask>`           | 已保存实时任务，ID 唯一        |
| `scheduleTimer_`      | `QTimer*`                             | 15 秒计划检查定时器            |
| `watcherHealthTimer_` | `QTimer*`                             | 30 秒监听健康检查定时器        |
| `realtimeWatchers_`   | `QHash<QString, RealtimeWatchState*>` | taskId 到监听状态的映射        |
| `retryTimers_`        | `QHash<QString, QTimer*>`             | 实时失败重试定时器             |
| `pendingJobs_`        | `QQueue<PendingJob>`                  | 串行等待队列                   |
| `pendingKeys_`        | `QSet<QString>`                       | 防止相同任务重复排队           |
| `retriggerKeys_`      | `QSet<QString>`                       | 记录实时任务运行期间再次变化   |
| `activeJob_`          | `optional<PendingJob>`                | 当前自动任务；同一时间最多一个 |
| `taskStates_`         | `QHash<QString, AutomaticTaskState>`  | 运行时状态                     |
| `runtimeStatuses_`    | `QHash<QString, QString>`             | 用户可见状态文本               |

##### 3.2.7.3 方法描述

| 方法                      | 返回类型    | 作用                                     | 前置/后置条件                | 验证用例                         |
| ------------------------- | ----------- | ---------------------------------------- | ---------------------------- | -------------------------------- |
| `start/stop`              | `void`      | 加载任务、启动或停止定时器、监听器和重试 | 重复调用保持幂等             | `automatic_backup_service_tests` |
| `saveScheduledTask`       | `QString`   | 验证、分配 ID、计算 nextRun 并保存       | 失败返回空 ID 并恢复原列表   | 配置与服务测试                   |
| `saveRealtimeTask`        | `QString`   | 验证、保存并刷新监听器                   | 不保存密码；失败恢复原列表   | 配置与服务测试                   |
| `calculateNextRun`        | `QDateTime` | 计算间隔、每日或每周下一时刻             | 返回值严格晚于基准时间       | 调度计算测试                     |
| `evaluateSchedules`       | `void`      | 检查配置、运行条件和到期任务             | 到期任务入队并更新 nextRun   | 离线恢复测试                     |
| `refreshRealtimeWatchers` | `void`      | 创建、停止或恢复实时监听器               | 只监听启用且源有效的目录     | 监听服务测试                     |
| `handleRealtimeChange`    | `void`      | 设置 dirty 并启动防抖/冷却               | 不直接执行备份               | 高频变化测试                     |
| `scheduleRealtimeRetry`   | `void`      | 持久化 5、30、120、600 秒退避            | 任务必须存在且启用           | 重试测试                         |
| `enqueueJob/processQueue` | `bool/void` | 去重、运行条件复查和串行提交             | 管理器空闲时最多启动一个任务 | 队列测试                         |
| `handleManagerFinished`   | `void`      | 更新结果、重试、retrigger 和下一个任务   | 只接受匹配 requestId         | 任务完成测试                     |

#### 3.2.8 自动任务辅助类组

##### 3.2.8.1 类描述

| 类                       | 作用                   | 生命周期                     |
| ------------------------ | ---------------------- | ---------------------------- |
| `AutomationConfigStore`  | 自动任务 JSON 仓储     | 随自动服务长期存在           |
| `BackupRetentionManager` | 受管版本路径和清理工具 | 无状态静态工具               |
| `DirectoryChangeMonitor` | Windows 递归目录监听   | 每个启用实时任务一个实例     |
| `SingleInstanceGuard`    | 当前用户单实例锁       | 从 `main` 开始持续到应用退出 |

##### 3.2.8.2 属性描述

| 类                       | 属性            | 说明                                |
| ------------------------ | --------------- | ----------------------------------- |
| `AutomationConfigStore`  | `filePath_`     | 默认由 `AppConfigLocation` 生成     |
| `DirectoryChangeMonitor` | `rootPath_`     | 当前监听根目录                      |
| `DirectoryChangeMonitor` | `workerThread_` | 调用 `ReadDirectoryChangesW` 的线程 |
| `DirectoryChangeMonitor` | `stopEvent_`    | Windows 停止事件句柄                |
| `SingleInstanceGuard`    | `lockFilePath_` | 当前用户应用数据目录中的锁路径      |
| `SingleInstanceGuard`    | `lockFile_`     | 唯一拥有的 `QLockFile`              |

##### 3.2.8.3 方法描述

| 类与方法                                 | 返回类型        | 说明                             | 验证用例                         |
| ---------------------------------------- | --------------- | -------------------------------- | -------------------------------- |
| `AutomationConfigStore::load/save`       | `bool`          | 读取或原子提交版本 1 JSON        | `automation_config_store_tests`  |
| `BackupRetentionManager::taskOutputRoot` | `QString`       | 生成 `AegisAuto/taskId` 目录     | `backup_retention_manager_tests` |
| `BackupRetentionManager::cleanup`        | `bool`          | 删除超出上限的最旧受管版本       | 保留策略测试                     |
| `DirectoryChangeMonitor::start/stop`     | `bool/void`     | 启动 Overlapped 目录监听并可取消 | `directory_change_monitor_tests` |
| `SingleInstanceGuard::tryAcquire`        | `AcquireResult` | 获得锁、报告已有实例或错误       | `single_instance_guard_tests`    |

#### 3.2.9 GUI 类组

##### 3.2.9.1 类描述

| 类                  | 作用                               | 生命周期与约束                 |
| ------------------- | ---------------------------------- | ------------------------------ |
| `MainWindow`        | 应用外壳、手动任务页面、日志和托盘 | 应用主窗口生命周期             |
| `AutomationPage`    | 定时与实时任务编辑器               | 由主窗口拥有，不直接访问 JSON  |
| `PipelineIndicator` | 备份或恢复阶段绘制                 | 只保存显示状态，不拥有业务任务 |
| `TaskToggleSwitch`  | 任务启用开关                       | 自动任务列表项的私有控件       |
| `FileDialogHelper`  | 统一 Qt 非原生文件/目录选择        | 无状态命名空间函数             |
| `ThemeColors`       | 统一颜色常量                       | 编译期常量                     |

##### 3.2.9.2 属性描述

| 类                  | 属性组                                       | 说明                                     |
| ------------------- | -------------------------------------------- | ---------------------------------------- |
| `MainWindow`        | `backupManager_`、`automaticBackupService_`  | GUI 使用的长期服务对象                   |
| `MainWindow`        | 备份/恢复编辑框、组合框和进度控件            | 保存用户当前输入和两个页面独立状态       |
| `MainWindow`        | `trayIcon_`、`allowClose_`、`trayHintShown_` | 控制托盘生命周期和显式退出               |
| `AutomationPage`    | 定时任务控件组                               | 名称、路径、输出、计划、星期、版本和状态 |
| `AutomationPage`    | 实时任务控件组                               | 名称、路径、输出、防抖、冷却、版本和状态 |
| `PipelineIndicator` | `direction_`、阶段状态                       | 控制绘制方向与节点高亮                   |

##### 3.2.9.3 方法描述

| 类与方法                               | 说明                               | 前置/后置条件                    |
| -------------------------------------- | ---------------------------------- | -------------------------------- |
| `MainWindow::startBackup/startRestore` | 读取控件、请求密码并调用管理器     | 输入无效时只显示错误，不启动线程 |
| `MainWindow::handleProgressChanged`    | 更新当前活动任务的进度和流水线     | 进度限制在 0 至 100 且不倒退     |
| `MainWindow::setupSystemTray`          | 建立托盘菜单及页面跳转             | 托盘不可用时不启用隐藏行为       |
| `MainWindow::closeEvent`               | 普通关闭隐藏到托盘，显式退出才结束 | 自动任务继续运行                 |
| `AutomationPage::saveScheduledEditor`  | 组装并保存定时任务                 | 服务返回空 ID 时显示错误         |
| `AutomationPage::saveRealtimeEditor`   | 组装并保存实时任务                 | 参数由服务层再次验证             |
| `PipelineIndicator::paintEvent`        | 按稳定尺寸绘制节点、连线和状态     | 不修改业务状态                   |

#### 3.2.10 共享数据对象

##### 3.2.10.1 对象描述

共享结构均按值传递，生命周期由调用栈、任务列表或清单对象管理。

##### 3.2.10.2 属性描述

| 对象                  | 主要属性                                                                | 约束                                  |
| --------------------- | ----------------------------------------------------------------------- | ------------------------------------- |
| `FilterConfig`        | extensions、nameKeyword、min/maxSizeBytes                               | 未设置值为 -1；最小值不得大于最大值   |
| `BackupConfig`        | sourcePath、targetRootDir、outputMode、算法、password、filter           | 自动任务不持久化 password             |
| `RestoreConfig`       | backupDir、restoreDir、overwriteExisting、password                      | password 仅 qbakze 需要               |
| `FileEntry`           | relativePath、size、lastModified、sha256                                | 路径安全；SHA-256 与内容一致          |
| `DirectoryEntry`      | relativePath、lastModified                                              | 路径安全                              |
| `LinkEntry`           | relativePath、targetPath、internalTargetRelativePath、targetIsDirectory | 内部目标为空表示外部链接              |
| `HardLinkEntry`       | relativePath、sourceRelativePath                                        | 源必须存在于普通文件清单              |
| `OperationResult`     | success、message、outputPath、分类计数、字节数                          | success 为 true 时输出和计数有效      |
| `ScheduledBackupTask` | ID、配置、计划、版本、运行时间和状态                                    | ID 唯一；间隔至少 1 分钟              |
| `RealtimeBackupTask`  | ID、配置、防抖、冷却、重试和状态                                        | 防抖 1 至 3600 秒；冷却 0 至 86400 秒 |

##### 3.2.10.3 方法描述

共享结构主要由字段组成。`FilterConfig::isEnabled` 在任一筛选条件设置时返回 true；其他行为由扫描器、引擎和自动服务实现。对应验证集中在扫描、清单、配置存储和自动服务测试中。

### 3.3 其它静态建模方式

#### 3.3.1 qbak 静态结构

```text
magic: QBAK0001
version: 1
entryCount
entry[]:
    type
    relativePath
    metadata
    payload（普通文件）
```

#### 3.3.2 qbakz V2 静态结构

```text
magic: QBAKZ002
version
algorithm
originalSize
blockSize
blockCount
block[]: mode + rawSize + storedSize + payload
footerMagic: QZEND002
originalSha256
```

#### 3.3.3 qbakze 静态结构

```text
magic: QBAKZE01
version
encryptionAlgorithm
kdfAlgorithm
opsLimit + memLimit
totalBytes + chunkSize
saltSize + nonceSize
salt + baseNonce
encryptedChunk[]
```

头部字节作为 AEAD Associated Data，明文块内部记录索引、载荷大小和结束标志。

## 4. 动态建模

动态建模选择系统最典型且最能体现对象协作的五个场景：手动备份、备份恢复、定时备份、实时备份和符号链接提权恢复。更多内部场景见 `sequence_diagrams.md`。

### 4.1 系统场景

#### 4.1.1 场景：手动备份

##### 4.1.1.1 场景描述

用户选择文件或目录，设置目标、筛选、输出方式和算法，然后启动备份。系统在后台扫描源、生成清单并根据输出模式生成目录、qbak、qbakz 或 qbakze。

参与对象：用户、`MainWindow`、`BackupManager`、`BackupEngine`、`FileScanner`、`BackupManifest` 和档案组件。

##### 4.1.1.2 顺序图

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant UI as MainWindow
    participant Manager as BackupManager
    participant Engine as BackupEngine
    participant Scanner as FileScanner
    participant Manifest as BackupManifest
    participant Package as BackupArchive
    participant Compress as CompressionArchive
    participant Encrypt as EncryptionArchive

    User->>UI: 配置源、目标、筛选和输出模式
    UI->>Manager: startBackup(config)
    Manager->>Engine: 工作线程调用 backupDirectory(config)
    Engine->>Scanner: 扫描文件、目录和链接
    Scanner-->>Engine: 返回分类结果
    loop 普通文件
        Engine->>Engine: 复制并计算 SHA-256
        Engine->>Manifest: addFile(entry)
    end
    Engine->>Manifest: 保存目录、链接和 manifest.json
    alt 目录输出
        Engine-->>Manager: 返回目录备份集
    else qbak
        Engine->>Package: createFromDirectory()
    else qbakz
        Engine->>Package: 生成临时 qbak
        Engine->>Compress: 4 MiB 分块压缩
    else qbakze
        Engine->>Package: 生成临时 qbak
        Engine->>Compress: 生成临时 qbakz
        Engine->>Encrypt: 1 MiB 分块认证加密
    end
    Engine-->>Manager: OperationResult
    Manager-->>UI: 进度、日志和最终结果
```

##### 4.1.1.3 流程说明

1. `MainWindow` 收集配置并校验必填字段；加密模式额外请求密码。
2. `BackupManager` 检查是否忙碌，空闲时创建工作线程。
3. `BackupEngine` 检查源、目标和递归路径风险。
4. 档案模式创建临时目录，并先执行标准目录备份。
5. `FileScanner` 应用筛选并分离普通文件、目录和符号链接。
6. 引擎识别硬链接、复制普通文件并计算 SHA-256。
7. `BackupManifest` 保存全部条目。
8. 根据输出模式执行打包、分块压缩和分块加密。
9. 所有阶段通过回调发送进度和日志，成功后提交最终输出。
10. 管理器清零密码副本并向界面发送结果。

#### 4.1.2 场景：备份恢复

##### 4.1.2.1 场景描述

用户选择目录或档案备份、恢复目标和覆盖策略。系统把档案逐级转换为标准目录备份，执行完整性和路径预检，再按目录、普通文件、硬链接和符号链接顺序恢复。

##### 4.1.2.2 顺序图

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant UI as MainWindow
    participant Engine as BackupEngine
    participant Archive as 解密、解压和解包组件
    participant Manifest as BackupManifest
    participant FS as Windows 文件系统
    participant Helper as WindowsLinkHelper

    User->>UI: 选择备份集、目标和覆盖策略
    UI->>Engine: 通过 BackupManager 启动恢复
    Engine->>Archive: 按扩展名转换为目录备份
    Archive-->>Engine: 标准目录备份集
    Engine->>Manifest: 加载并验证清单
    Engine->>FS: 校验文件 SHA-256 和路径链
    Engine->>FS: 预检已有硬链接源
    Engine->>FS: 创建目录
    loop 普通文件
        Engine->>FS: 临时写入、校验并提交
    end
    loop 硬链接
        Engine->>FS: CreateHardLinkW()
    end
    loop 符号链接
        Engine->>Helper: 普通权限创建或按需提权
    end
    Engine-->>UI: 返回恢复和跳过数量
```

##### 4.1.2.3 流程说明

1. qbakze 先解密为临时 qbakz，qbakz 再解压为临时 qbak，qbak 最后解包。
2. 引擎加载清单并拒绝不安全相对路径、损坏格式和缺失备份文件。
3. 在创建恢复目录前验证备份文件 SHA-256 和已有硬链接源内容。
4. 创建清单目录后逐个恢复普通文件。
5. 普通文件使用临时输出，哈希一致后才提交。
6. 不允许覆盖时跳过已有目标并计数。
7. 普通文件完成后创建硬链接，保证源文件已经存在。
8. 最后恢复符号链接，内部目标指向恢复目录，外部目标保留原值。
9. 整个任务不全局回滚，但单个已提交文件保证有效。

#### 4.1.3 场景：定时备份

##### 4.1.3.1 场景描述

系统按间隔、每日或每周计划检查定时任务。任务到期且源和目标可用时进入串行队列；路径暂时不可用时保持任务并显示等待状态。

##### 4.1.3.2 顺序图

```mermaid
sequenceDiagram
    autonumber
    actor Clock as 系统时钟
    participant Timer as 15 秒 QTimer
    participant Auto as AutomaticBackupService
    participant Queue as 自动任务队列
    participant Manager as BackupManager
    participant Store as AutomationConfigStore
    participant View as AutomationPage

    Clock->>Timer: timeout
    Timer->>Auto: evaluateSchedules()
    Auto->>Auto: 验证配置和运行条件
    alt 源或目标不可用
        Auto-->>View: 等待运行条件恢复
    else 未到 nextRun
        Auto-->>View: 等待下次执行
    else 已到期
        Auto->>Queue: 按 S:taskId 去重入队
        Auto->>Auto: 计算新的 nextRun
        Auto->>Store: 保存调度状态
        Queue->>Manager: 空闲时 startBackup()
        Manager-->>Auto: progressChanged 和 taskFinished
        Auto->>Store: 保存 lastRun 和 lastStatus
        Auto-->>View: 更新任务状态
    end
```

##### 4.1.3.3 流程说明

1. 计划定时器每 15 秒调用 `evaluateSchedules`。
2. 服务忽略停用任务，并验证任务配置。
3. 源或目标不可用时进入 `WaitingForSource`，不删除任务或推进计划。
4. `nextRun` 无效时按计划类型重新计算并保存。
5. 到期任务使用 `S:taskId` 去重并进入队列。
6. 服务立即计算下一次执行时间，避免同一到期点重复入队。
7. 管理器空闲时执行备份并在成功后清理超额版本。
8. 最终保存 `lastRun`、`lastStatus` 和可能的清理警告。

#### 4.1.4 场景：实时备份

##### 4.1.4.1 场景描述

Windows 报告监听目录变化后，系统使用防抖和冷却合并事件，再进入自动任务队列。失败时使用持久化退避重试，监听失效时由健康检查恢复。

##### 4.1.4.2 顺序图

```mermaid
sequenceDiagram
    autonumber
    actor FS as Windows 文件系统
    participant Monitor as DirectoryChangeMonitor
    participant Auto as AutomaticBackupService
    participant Debounce as 防抖 QTimer
    participant Queue as 自动任务队列
    participant Manager as BackupManager
    participant Retry as 重试 QTimer

    Monitor->>FS: ReadDirectoryChangesW()
    FS-->>Monitor: 目录变化通知
    Monitor-->>Auto: sourceChanged()
    Auto->>Debounce: 按防抖和剩余冷却时间启动
    opt 防抖期间继续变化
        FS-->>Monitor: 新变化
        Auto->>Debounce: 重新计时
    end
    Debounce-->>Auto: timeout
    Auto->>Queue: 按 R:taskId 去重入队
    Queue->>Manager: 空闲时 startBackup()
    alt 备份成功
        Manager-->>Auto: success
        Auto->>Auto: 清除重试并处理 retriggerKey
    else 备份失败
        Manager-->>Auto: failure
        Auto->>Retry: 按 5、30、120、600 秒退避
        Retry-->>Auto: 重新检查并入队
    end
```

##### 4.1.4.3 流程说明

1. `DirectoryChangeMonitor` 在独立线程中递归等待目录变化。
2. 收到变化后只发送 `sourceChanged`，不在监听线程执行备份。
3. 自动服务设置 `dirty` 并按防抖和剩余冷却时间启动单次定时器。
4. 连续变化会重启定时器，从而合并为一个稳定事件。
5. 防抖结束后任务使用 `R:taskId` 去重入队。
6. 相同实时任务正在运行时记录 `retriggerKey`，完成后再执行一次。
7. 失败后按 5、30、120、600 秒退避并保存重试状态。
8. 30 秒健康检查负责恢复失效监听；没有变化时不会无条件备份。

#### 4.1.5 场景：符号链接按需提权恢复

##### 4.1.5.1 场景描述

恢复符号链接时先尝试普通权限创建。只有 Windows 返回权限不足时，主进程才使用 `runas` 启动同一可执行程序作为隐藏 helper。

##### 4.1.5.2 顺序图

```mermaid
sequenceDiagram
    autonumber
    participant Engine as BackupEngine
    participant WinAPI as CreateSymbolicLinkW
    participant Helper as WindowsLinkHelper
    actor UAC as Windows UAC
    participant Elevated as Aegis helper

    Engine->>WinAPI: 尝试普通权限创建符号链接
    alt 创建成功
        WinAPI-->>Engine: success
    else 权限不足
        WinAPI-->>Engine: ERROR_PRIVILEGE_NOT_HELD
        Engine->>Helper: createLinkWithElevation()
        Helper->>UAC: ShellExecuteExW(runas)
        alt 用户或策略允许
            UAC->>Elevated: 启动隐藏 helper
            Elevated->>WinAPI: 管理员权限创建链接
            Elevated-->>Helper: 返回退出码或错误文件
            Helper-->>Engine: 返回创建结果
        else 用户拒绝
            UAC-->>Helper: ERROR_CANCELLED
            Helper-->>Engine: 返回授权取消错误
        end
    end
```

##### 4.1.5.3 流程说明

1. 引擎校验链接放置路径和内部目标相对路径。
2. 如果允许覆盖，只安全删除文件或已有链接，不把普通目录替换为链接。
3. 首次调用携带 `ALLOW_UNPRIVILEGED_CREATE` 标志。
4. 只有 `ERROR_PRIVILEGE_NOT_HELD` 进入 helper 流程，其他错误直接报告。
5. helper 参数包含链接路径、目标、目录标志和唯一错误文件。
6. `ShellExecuteExW` 使用 `runas`；UAC 是否显示由系统策略决定。
7. 主进程等待 helper，读取退出码和可选错误文件。
8. 成功后删除临时错误文件，失败时向用户显示具体原因。

### 4.2 系统状态

自动任务是系统中状态最多、转换最复杂的对象，因此选取 `AutomaticTaskState` 作为状态建模对象。手动备份和恢复只有空闲、运行、成功或失败，已由 `BackupManager::isRunning` 和结果信号表达，不单独绘制状态图。

#### 4.2.1 自动任务状态切换

##### 4.2.1.1 状态描述

| 状态                 | 业务含义                               | 适用任务           |
| -------------------- | -------------------------------------- | ------------------ |
| `Disabled`           | 用户停用任务，不调度也不监听           | 定时、实时         |
| `WaitingForSource`   | 源或目标运行条件暂不可用               | 定时、实时         |
| `WaitingForSchedule` | 配置有效，等待 `nextRun`               | 定时               |
| `Watching`           | 实时监听器正常运行                     | 实时               |
| `Debouncing`         | 检测到变化，等待连续事件稳定或冷却结束 | 实时               |
| `Queued`             | 已进入自动任务串行队列                 | 定时、实时         |
| `Running`            | `BackupManager` 正在执行该任务         | 定时、实时         |
| `RetryWaiting`       | 实时任务失败，等待退避重试             | 实时               |
| `Cleaning`           | 为版本清理预留的枚举状态               | 当前代码未显式进入 |
| `Succeeded`          | 最近一次自动任务成功                   | 定时、实时         |
| `Failed`             | 配置无效或最近一次任务失败             | 定时、实时         |

##### 4.2.1.2 状态转换图

```mermaid
stateDiagram-v2
    direction LR

    [*] --> Disabled: 任务未启用
    [*] --> WaitingForSchedule: 加载已启用定时任务
    [*] --> WaitingForSource: 加载已启用实时任务

    Disabled --> WaitingForSchedule: 启用定时任务
    Disabled --> WaitingForSource: 启用实时任务

    WaitingForSchedule --> WaitingForSource: 源或目标不可用
    WaitingForSource --> WaitingForSchedule: 定时任务条件恢复且未到期
    WaitingForSchedule --> Queued: nextRun 到期
    WaitingForSource --> Queued: 定时任务条件恢复且已到期

    WaitingForSource --> Watching: 实时目录可用并建立监听
    Watching --> Debouncing: 收到目录变化
    Debouncing --> Debouncing: 再次变化并重置计时
    Debouncing --> Queued: 防抖和冷却结束

    Queued --> Running: 管理器空闲并通过运行检查
    Queued --> WaitingForSource: 定时任务运行条件失效
    Queued --> RetryWaiting: 实时任务运行条件失效

    Running --> Succeeded: 备份成功
    Running --> Failed: 备份失败
    Failed --> RetryWaiting: 实时任务安排退避
    RetryWaiting --> Queued: 重试到期且条件有效
    RetryWaiting --> RetryWaiting: 条件仍无效并继续退避

    Succeeded --> WaitingForSchedule: 定时任务等待下一计划
    Failed --> WaitingForSchedule: 定时任务等待下一计划
    Succeeded --> Watching: 实时任务继续监听
    Succeeded --> Queued: 运行期间再次发生变化

    WaitingForSchedule --> Disabled: 用户停用
    WaitingForSource --> Disabled: 用户停用
    Watching --> Disabled: 用户停用
    Debouncing --> Disabled: 用户停用
    RetryWaiting --> Disabled: 用户停用

    state "Cleaning（预留状态，当前版本不进入）" as Cleaning
```

##### 4.2.1.3 状态图说明

1. 新建但未启用的任务进入 `Disabled`。
2. 已启用定时任务进入 `WaitingForSchedule`，已启用实时任务先进入 `WaitingForSource` 并准备监听。
3. 定时任务在任何计划检查中发现源或目标不可用时进入 `WaitingForSource`；条件恢复后根据是否到期进入等待或排队。
4. 实时任务成功建立监听后进入 `Watching`，收到变化后进入 `Debouncing`。
5. 防抖期间的新变化重置计时器，状态保持不变。
6. 任务进入 `Queued` 后必须等待 `BackupManager` 空闲，并再次检查运行条件。
7. 运行条件在出队时失效：定时任务返回等待源，实时任务进入退避重试。
8. `Running` 成功后进入 `Succeeded`；失败后短暂进入 `Failed`。
9. 实时失败随后进入 `RetryWaiting`，到期后重新检查并入队；条件仍无效则继续退避。
10. 定时成功或失败后，在下一次计划检查中回到 `WaitingForSchedule`。
11. 实时成功后恢复 `Watching`；若运行期间再次变化，则由 `retriggerKey` 直接重新排队。
12. 用户停用任务时停止调度、监听和重试并进入 `Disabled`。
13. `Cleaning` 当前只存在于枚举中。实际版本清理由 `BackupManager` 在任务成功后同步执行，并通过后处理警告反馈，没有显式切换该状态。
