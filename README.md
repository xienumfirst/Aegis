# Aegis

[English](README_EN.md)

![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C.svg)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52.svg)
![Platform](https://img.shields.io/badge/platform-Windows-0078D4.svg)
![Build](https://img.shields.io/badge/build-CMake-064F8C.svg)

Aegis 是一款使用 C++17 与 Qt 6 Widgets 开发的 Windows 本地数据备份应用。它围绕“可备份、可校验、可恢复”设计，支持手动备份、打包、分块压缩、认证加密、定时备份、实时目录监听以及备份结果邮件通知。

本项目采用 GUI、服务层和核心业务层分离的结构，压缩与加密模块使用策略模式，主要业务逻辑可以脱离界面进行自动化测试。

![Aegis 备份页面](GUIpicture/image%20copy.png)

## 核心功能

### 手动备份与恢复

- 备份单个文件或完整目录，并递归保留目录结构和空目录。
- 按扩展名、文件名关键字、最小大小和最大大小筛选文件。
- 通过 `manifest.json` 记录文件大小、修改时间和 SHA-256，恢复时校验完整性。
- 自动识别并恢复目录备份、`.qbak`、`.qbakz` 和 `.qbakze`。
- 支持“覆盖已有文件”或“跳过已有文件”的恢复策略。
- 对归档路径、相对路径和 Windows 重解析点进行安全检查，降低路径逃逸风险。

### Windows 链接处理

- 备份和恢复文件符号链接、目录符号链接与 NTFS 硬链接。
- 符号链接目标在备份集内时，恢复后指向恢复目录中的对应目标。
- 符号链接目标不在备份集内时，保留原始外部目标。
- 同一硬链接组同时被备份时，恢复后继续共享同一个底层文件。
- `.lnk` 快捷方式按普通文件处理。
- 创建符号链接权限不足时，可以按需请求 Windows UAC 辅助恢复。

### 压缩与加密

| 类型 | 支持项 | 实现说明 |
| --- | --- | --- |
| 压缩 | RLE、Huffman、Deflate、LZ4 | RLE 与 Huffman 自行实现；Deflate 使用 Qt；LZ4 使用内置源码 |
| 加密 | XChaCha20-Poly1305-IETF、AES-256-GCM、AEGIS-256 | 基于 libsodium 的 AEAD 策略，按硬件能力提供算法 |
| 密码派生 | Argon2id | 使用随机盐和受控 KDF 参数派生密钥 |
| 完整性 | SHA-256、AEAD associated data | 检测内容损坏、密码错误以及加密头部或密文篡改 |

压缩归档按 4 MiB 分块处理，加密按 1 MiB 明文块处理，因此不需要把整个大型备份包一次性读入内存。当某个压缩块无法有效缩小时，容器会以 Raw 模式保存该块，避免无意义的明显膨胀。

### 自动备份

- 定时任务支持按间隔、每天和每周执行。
- 实时任务使用 Windows 目录变化通知，仅在监听目录发生变化后触发备份。
- 支持变化防抖、最短备份间隔、失败退避重试和源目录恢复检测。
- 每个任务可以设置保留版本数，成功后自动清理最旧的受管备份。
- 自动任务配置通过原子写入保存到 `automation.json`。
- 程序关闭到系统托盘后，定时和实时任务继续运行。
- 单实例保护避免多个调度器重复执行同一批任务。

自动任务目前支持目录、`.qbak` 和 `.qbakz` 输出。自动加密任务尚未开放，因为无人值守加密需要安全地长期托管备份密码，而项目不会把明文密码写入 JSON。

### 邮件通知

- 定时备份可以在成功、失败或两种情况下发送结果邮件。
- 支持 SMTP over SSL/TLS 和 STARTTLS。
- libcurl 使用 Windows Schannel，不要求额外安装 OpenSSL 或 CA 文件。
- SMTP 授权码保存在当前 Windows 用户的凭据管理器中，目标名为 `Aegis/SMTP`。
- `automation.json` 只保存非敏感 SMTP 设置；测试收件人属于一次性输入，不会持久化。

## 备份格式

| 输出 | 后缀 | 处理流程 | 用途 |
| --- | --- | --- | --- |
| 目录备份 | 目录 | 扫描 -> 复制 -> 清单 | 可直接浏览的备份 |
| 打包备份 | `.qbak` | 目录备份 -> 自定义二进制归档 | 将备份集保存为单文件 |
| 压缩备份 | `.qbakz` | `.qbak` -> 分块压缩 | 减少适合压缩的数据体积 |
| 加密备份 | `.qbakze` | `.qbakz` -> Argon2id -> 分块 AEAD | 保护备份内容与完整性 |

恢复流程会根据输入类型按需执行解密、解压和解包，然后再恢复文件、硬链接与符号链接。

## 技术架构

```text
Qt Widgets GUI
    |
    v
Service layer
    |- BackupManager
    |- AutomaticBackupService
    |- DirectoryChangeMonitor
    |- BackupRetentionManager
    |- EmailNotificationService
    v
Core layer
    |- FileScanner / BackupManifest / BackupEngine
    |- BackupArchive / CompressionArchive
    |- CompressionStrategy / EncryptionStrategy
    |- WindowsLinkHelper / FileSystemUtils
```

- **GUI 层**：负责参数输入、任务管理、日志、进度和系统托盘交互。
- **服务层**：负责任务编排、后台线程、调度、目录监听、版本保留和邮件通知。
- **核心层**：负责扫描、清单、复制、恢复、归档、压缩、加密和链接处理。
- **第三方层**：内置 libsodium、libcurl 和 LZ4 源码，由 CMake 统一构建。

更完整的构件关系见 [构件图](out/charts/component/component.png) 和 [系统设计文档](system_design.md)。

## 项目结构

```text
.
|- code/
|  |- CMakeLists.txt
|  |- src/
|  |  |- core/        # 备份、恢复、归档、压缩、加密和文件系统逻辑
|  |  |- service/     # 后台任务、自动备份、版本管理和邮件通知
|  |  `- gui/         # Qt Widgets 界面
|  |- resources/      # QSS、图标、资源文件和 Windows manifest
|  |- tests/          # Qt Test 自动化测试及手动 SMTP 诊断程序
|  `- third_party/    # libsodium、libcurl、LZ4
|- charts/            # PlantUML 源文件
|- out/charts/        # 导出的 UML 图片
|- GUIpicture/        # 界面截图
`- *.md               # 需求、设计、测试和边界文档
```

## 构建环境

当前工程主要面向 64 位 Windows，已在以下组合中构建和测试：

- Windows 10/11
- Qt 6.11.1（Core、Widgets、Test）
- CMake 3.31.1
- Ninja
- MinGW-w64 GCC 13.1.0

最低代码要求为 CMake 3.16、支持 C++17 的编译器和 Qt 6。建议使用与 Qt 套件匹配的 MinGW 编译器。

第三方源码已经位于 `code/third_party/`，正常构建不需要另外下载或安装 libsodium、libcurl、LZ4 或 OpenSSL。

## 构建与运行

在项目根目录执行以下命令，并将 Qt 路径替换为本机安装路径：

```powershell
cmake -S code -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64"
cmake --build build --target code
./build/code.exe
```

Windows 下如果能够找到 `windeployqt`，构建完成后 CMake 会自动把所需 Qt 运行库部署到可执行文件目录。

程序默认以普通用户权限启动。只有确实希望每次启动都请求管理员权限时，才使用：

```powershell
cmake -S code -B build-admin -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64" -DAEGIS_ELEVATE_ON_START=ON
```

通常无需启用该选项；符号链接恢复可以在需要时单独请求 UAC。

## 运行测试

```powershell
cmake --build build --target all
ctest --test-dir build --output-on-failure
```

工程目前定义了 16 个自动化测试目标，覆盖扫描、清单、目录备份、归档、恢复策略、压缩、加密、自动任务、目录监听、版本保留、单实例与邮件消息构造等模块。

### 手动 SMTP 诊断

真实 SMTP 测试不会加入普通构建和 CTest，因为执行它会发送邮件：

```powershell
Copy-Item code/tests/SmtpManualConfig.example.h code/tests/SmtpManualConfig.local.h
# 编辑 SmtpManualConfig.local.h，填写测试账号、授权码和收件人
cmake --build build --target smtp_manual_test
./build/smtp_manual_test.exe
```

`SmtpManualConfig.local.h` 已加入 `.gitignore`，不要提交真实邮箱授权码。

## 配置与敏感数据

- 自动任务与非敏感 SMTP 配置：`%LOCALAPPDATA%/Aegis/Aegis/automation.json`
- SMTP 授权码：Windows Credential Manager，凭据目标 `Aegis/SMTP`
- 加密备份密码：仅用于当前手动任务，不保存到自动任务 JSON

发布日志、截图或 Issue 前，请检查其中是否包含本机路径、邮箱地址或其他个人信息。

## 当前边界

- 当前版本仅面向 Windows，链接恢复逻辑依赖 Windows API 和 NTFS 能力。
- 自动任务依赖 Aegis 进程持续运行；尚未实现开机自启、Windows 服务或任务计划程序集成。
- 备份时源文件仍可能被其他程序修改；当前未集成 Windows VSS 快照。
- 文件 ACL、属主、备用数据流和完整 NTFS 安全元数据不会全部保留。
- 整个恢复任务不提供全局事务回滚，但单文件和归档输出使用原子提交降低损坏风险。
- ZIP、视频、图片等已压缩数据再次压缩时，体积可能几乎不变。
- 加密密码无法找回；密码丢失后 `.qbakze` 无法恢复。
- AES-256-GCM 与 AEGIS-256 是否可用取决于目标 CPU；XChaCha20-Poly1305-IETF 兼容性更广。

详细说明见 [软件边界](software_boundaries.md) 和 [恢复策略](restore_strategy.md)。

## 项目文档

- [需求分析](requirements_analysis.md)
- [功能需求与用例](functional_requirements.md)
- [系统设计](system_design.md)
- [时序图](sequence_diagrams.md)
- [测试方案与结果](test.md)
- [恢复策略](restore_strategy.md)
- [软件边界](software_boundaries.md)
- [PlantUML 图表源文件](charts/)

## 第三方组件

| 组件 | 版本 | 用途 | 许可证文件 |
| --- | --- | --- | --- |
| libsodium | 1.0.22 | Argon2id 与 AEAD 加密 | `code/third_party/libsodium_stable/LICENSE` |
| libcurl | 8.21.0 | SMTP/SMTPS 邮件发送 | `code/third_party/libcurl/COPYING` |
| LZ4 | 1.10.0 | 高速无损压缩 | `code/third_party/lz4/LICENSE` |

Qt 由本机开发环境提供，并遵循 Qt 自身的许可条款。

## 许可证

本项目采用 [MIT License](LICENSE) 开源许可证。你可以在遵守许可证条款并保留版权及许可声明的前提下使用、复制、修改、合并、发布和分发本项目代码。

项目内置的第三方组件不适用本项目的 MIT License，仍分别遵循其各自目录中提供的许可证条款。
