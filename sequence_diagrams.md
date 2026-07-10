# Aegis 时序图草案

以下时序图基于 `code` 目录当前实现整理，适合直接在 StarUML 或报告中作为参考。

## 1. 任务启动时序图

适用于备份和还原两个入口，核心是 `MainWindow -> BackupManager -> BackupEngine` 的异步调度链路。

```mermaid
sequenceDiagram
    actor 用户
    participant 界面 as MainWindow
    participant 管理器 as BackupManager
    participant 线程 as QThread
    participant 引擎 as BackupEngine
    participant 日志 as 日志页/状态栏

    用户->>界面: 点击“开始备份”或“开始还原”
    界面->>界面: 校验输入路径与参数
    opt 需要密码
        界面->>用户: 弹出密码对话框
        用户-->>界面: 输入密码
    end
    界面->>日志: appendLog(准备开始任务)
    界面->>管理器: startBackup(config) / startRestore(config)
    管理器->>线程: 创建后台任务
    线程->>引擎: backupDirectory(config) / restoreDirectory(config)
    引擎-->>管理器: 通过回调发送 progressChanged / logMessage
    管理器-->>界面: progressChanged(percent)
    管理器-->>界面: logMessage(message)
    管理器-->>界面: taskFinished(success, message)
    界面->>日志: updateStatusPill / 追加最终结果
```

## 2. 备份流程时序图

这张图体现备份主干：扫描 -> 记录清单 -> 打包 -> 压缩 -> 加密。

```mermaid
sequenceDiagram
    actor 用户
    participant 界面 as MainWindow
    participant 管理器 as BackupManager
    participant 引擎 as BackupEngine
    participant 扫描器 as FileScanner
    participant 清单 as BackupManifest
    participant 打包 as BackupArchive
    participant 压缩 as CompressionArchive
    participant 加密 as EncryptionArchive

    用户->>界面: 选择源路径和输出目录
    用户->>界面: 点击“开始备份”
    界面->>管理器: startBackup(config)
    管理器->>引擎: backupDirectory(config)
    引擎->>扫描器: scanDirectories / scanFiles / scanLinks
    扫描器-->>引擎: 返回文件、目录、链接列表
    loop 逐项处理目录/文件/链接
        引擎->>清单: addDirectory / addFile / addLink / addHardLink
        引擎-->>界面: logMessage(已记录/已备份)
        引擎-->>界面: progressChanged(percent)
    end
    引擎->>清单: saveTo(manifest.json)
    alt 目录备份
        引擎-->>管理器: 结束并返回备份目录
    else 打包备份 .qbak
        引擎->>打包: createFromDirectory()
        打包-->>引擎: 生成 qbak
        opt 压缩备份 .qbakz
            引擎->>压缩: compressFile(qbak, qbakz, algorithm)
        end
        opt 加密压缩备份 .qbakze
            引擎->>加密: encryptFile(qbakz, qbakze, password, algorithm)
        end
    end
    引擎-->>管理器: taskFinished(success, message)
```

## 3. 还原流程时序图

这张图体现还原主干：识别备份类型 -> 解密 -> 解压 -> 解包 -> 读取清单 -> 恢复文件与链接。

```mermaid
sequenceDiagram
    actor 用户
    participant 界面 as MainWindow
    participant 管理器 as BackupManager
    participant 引擎 as BackupEngine
    participant 清单 as BackupManifest
    participant 打包 as BackupArchive
    participant 压缩 as CompressionArchive
    participant 加密 as EncryptionArchive
    participant 文件系统 as Windows文件系统

    用户->>界面: 选择备份集和还原目标
    用户->>界面: 点击“开始还原”
    界面->>管理器: startRestore(config)
    管理器->>引擎: restoreDirectory(config)

    alt 输入的是 .qbakze
        引擎->>加密: decryptFile(qbakze, qbakz, password)
    end
    alt 输入的是 .qbakz 或 .qbakze
        引擎->>压缩: decompressFile(qbakz, qbak)
    end
    alt 输入的是单文件包
        引擎->>打包: extractToDirectory(qbak, 临时目录)
    end

    引擎->>清单: loadFrom(manifest.json)
    loop 恢复目录
        引擎->>文件系统: mkdir / mkpath
        引擎-->>界面: logMessage(已创建目录)
    end
    loop 恢复普通文件
        引擎->>文件系统: copyFileWithMetadata()
        引擎->>引擎: hashFile() 校验 SHA-256
        引擎-->>界面: logMessage(已还原文件)
    end
    loop 恢复硬链接
        引擎->>文件系统: createHardLink()
    end
    loop 恢复符号链接
        引擎->>文件系统: createLink()
    end
    引擎-->>管理器: taskFinished(success, message)
    管理器-->>界面: taskFinished(success, message)
```

## 4. 配置解析与界面切换时序图

这张图可选，用来展示程序启动后如何进入页面，并绑定样式、快捷方式和窗口。

```mermaid
sequenceDiagram
    participant 启动器 as main()
    participant Qt as QApplication
    participant 样式 as QFontDatabase/QSS
    participant 链接助手 as WindowsLinkHelper
    participant 主窗体 as MainWindow

    启动器->>Qt: 创建 QApplication
    启动器->>样式: 加载字体与 theme.qss
    启动器->>链接助手: handleCommandLine(arguments)
    alt 需要处理命令行链接
        链接助手-->>启动器: 返回并退出
    else 正常启动
        启动器->>主窗体: 创建并显示 MainWindow
        主窗体->>主窗体: 初始化侧边栏 / 页面 / 管理器
    end
```

## 5. 精简版图形建议

如果你要把图做得更接近“教学报告截图”那种紧凑排版，建议改用下面这种更短的消息版本。它们的参与者更少，分支框也更容易收在图内。

### 5.1 任务启动精简版

```mermaid
sequenceDiagram
    actor 用户
    participant 界面 as MainWindow
    participant 管理器 as BackupManager
    participant 引擎 as BackupEngine

    用户->>界面: 1 选择任务并点击开始
    界面->>界面: 2 校验输入参数
    opt 需要密码
        界面->>用户: 3 输入密码
        用户-->>界面: 4 返回密码
    end
    界面->>管理器: 5 启动后台任务
    管理器->>引擎: 6 执行备份/还原
    引擎-->>管理器: 7 进度与日志回调
    管理器-->>界面: 8 更新界面状态
```

### 5.2 备份流程精简版

```mermaid
sequenceDiagram
    actor 用户
    participant 界面 as MainWindow
    participant 管理器 as BackupManager
    participant 引擎 as BackupEngine
    participant 扫描器 as FileScanner
    participant 清单 as BackupManifest

    用户->>界面: 1 选择源和输出目录
    用户->>界面: 2 点击开始备份
    界面->>管理器: 3 startBackup()
    管理器->>引擎: 4 backupDirectory()
    引擎->>扫描器: 5 扫描文件/目录/链接
    扫描器-->>引擎: 6 返回扫描结果
    loop 处理条目
        引擎->>清单: 7 写入清单
        引擎-->>界面: 8 进度/日志
    end
    引擎-->>管理器: 9 完成
```

### 5.3 还原流程精简版

```mermaid
sequenceDiagram
    actor 用户
    participant 界面 as MainWindow
    participant 管理器 as BackupManager
    participant 引擎 as BackupEngine
    participant 清单 as BackupManifest
    participant 文件系统 as WindowsFileSystem

    用户->>界面: 1 选择备份集和目标目录
    用户->>界面: 2 点击开始还原
    界面->>管理器: 3 startRestore()
    管理器->>引擎: 4 restoreDirectory()
    引擎->>清单: 5 读取 manifest.json
    loop 恢复内容
        引擎->>文件系统: 6 写入文件/目录/链接
        引擎-->>界面: 7 进度/日志
    end
    引擎-->>管理器: 8 完成
```

## 6. 建议你报告里怎么放

- 图 1：任务启动时序图
- 图 2：备份流程时序图
- 图 3：还原流程时序图
- 图 4：启动与配置时序图（可选）
- 图 5：精简版时序图（用于最终美化，推荐替代上面较长的草图）

## 7. 对应代码位置

- [main.cpp](code/src/main.cpp)
- [MainWindow.cpp](code/src/gui/MainWindow.cpp)
- [BackupManager.cpp](code/src/service/BackupManager.cpp)
- [BackupEngine.cpp](code/src/core/BackupEngine.cpp)
- [BackupArchive.cpp](code/src/core/BackupArchive.cpp)
- [CompressionStrategy.cpp](code/src/core/CompressionStrategy.cpp)
- [EncryptionStrategy.cpp](code/src/core/EncryptionStrategy.cpp)

## 8. Final ASCII-safe versions

Use these versions for the final StarUML output. All labels are ASCII only, and the participants are kept short so the frames stay within bounds.

### 8.1 Task start

```mermaid
sequenceDiagram
    actor User
    participant UI as MainWindow
    participant M as BackupManager
    participant E as BackupEngine

    User->>UI: 1 Select task and press Start
    UI->>UI: 2 Validate inputs
    opt Password required
        UI->>User: 3 Prompt password
        User-->>UI: 4 Return password
    end
    UI->>M: 5 Start background task
    M->>E: 6 Execute backup/restore
    E-->>M: 7 Progress and log callbacks
    M-->>UI: 8 Update UI state
```

### 8.2 Backup flow

```mermaid
sequenceDiagram
    actor User
    participant UI as MainWindow
    participant M as BackupManager
    participant E as BackupEngine
    participant S as FileScanner
    participant MF as BackupManifest

    User->>UI: 1 Select source and output
    User->>UI: 2 Press Start Backup
    UI->>M: 3 startBackup()
    M->>E: 4 backupDirectory()
    E->>S: 5 Scan files, dirs, links
    S-->>E: 6 Return scan result
    loop Process entries
        E->>MF: 7 Write manifest
        E-->>UI: 8 Log and progress
    end
    E-->>M: 9 Done
```

### 8.3 Restore flow

```mermaid
sequenceDiagram
    actor User
    participant UI as MainWindow
    participant M as BackupManager
    participant E as BackupEngine
    participant MF as BackupManifest
    participant FS as FileSystem

    User->>UI: 1 Select backup set and target
    User->>UI: 2 Press Start Restore
    UI->>M: 3 startRestore()
    M->>E: 4 restoreDirectory()
    E->>MF: 5 Read manifest.json
    loop Restore content
        E->>FS: 6 Write files, dirs, links
        E-->>UI: 7 Log and progress
    end
    E-->>M: 8 Done
```

## 9. Careful final set

These are the versions to use for the final redraw in StarUML. They keep the number of participants low and avoid long labels so the frames stay compact.

### 9.1 Start and dispatch

```mermaid
sequenceDiagram
    actor U as User
    participant UI as MainWindow
    participant M as BackupManager
    participant E as BackupEngine

    U->>UI: 1 Select task and press Start
    UI->>UI: 2 Validate inputs
    opt Password required
        UI->>U: 3 Prompt password
        U-->>UI: 4 Return password
    end
    UI->>M: 5 Start background task
    M->>E: 6 backupDirectory() / restoreDirectory()
    E-->>M: 7 Progress and log callbacks
    M-->>UI: 8 Update UI state
```

### 9.2 Backup execution

```mermaid
sequenceDiagram
    actor U as User
    participant UI as MainWindow
    participant M as BackupManager
    participant E as BackupEngine
    participant S as FileScanner
    participant MF as BackupManifest

    U->>UI: 1 Select source and output
    U->>UI: 2 Press Start Backup
    UI->>M: 3 startBackup()
    M->>E: 4 backupDirectory(config)
    E->>S: 5 scanDirectories / scanFiles / scanLinks
    S-->>E: 6 scan result
    loop per entry
        E->>MF: 7 add item to manifest
        E-->>UI: 8 log / progress
    end
    opt package output
        E->>E: 9 create qbak
        opt compressed output
            E->>E: 10 compress to qbakz
        end
        opt encrypted output
            E->>E: 11 encrypt to qbakze
        end
    end
    E-->>M: 12 done
```

### 9.3 Restore execution

```mermaid
sequenceDiagram
    actor U as User
    participant UI as MainWindow
    participant M as BackupManager
    participant E as BackupEngine
    participant MF as BackupManifest
    participant FS as FileSystem

    U->>UI: 1 Select backup set and target
    U->>UI: 2 Press Start Restore
    UI->>M: 3 startRestore()
    M->>E: 4 restoreDirectory(config)
    alt encrypted input
        E->>E: 5 decrypt qbakze to qbakz
    end
    alt compressed input
        E->>E: 6 decompress qbakz to qbak
    end
    alt archive input
        E->>E: 7 unpack qbak
    end
    E->>MF: 8 load manifest.json
    loop restore entries
        E->>FS: 9 write file / dir / link
        E-->>UI: 10 log / progress
    end
    E-->>M: 11 done
```
