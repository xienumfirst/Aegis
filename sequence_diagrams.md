# Aegis 系统时序图设计

本文档使用 Mermaid `sequenceDiagram` 描述 Aegis 当前代码中的主要动态协作流程。图中只展示关键对象和消息，省略普通 getter、界面布局和不影响业务顺序的内部调用。

## 1. 时序图范围

| 编号 | 时序图 | 主要代码范围 |
| --- | --- | --- |
| SD-01 | 应用启动与自动服务初始化 | `main.cpp`、`MainWindow`、`SingleInstanceGuard`、`AutomaticBackupService` |
| SD-02 | 自动任务配置维护 | `AutomationPage`、`AutomaticBackupService`、`AutomationConfigStore` |
| SD-03 | 通用异步任务执行 | `MainWindow`、`BackupManager`、`QThread`、`BackupEngine` |
| SD-04 | 手动备份主流程 | `BackupEngine`、`FileScanner`、`BackupManifest`、档案模块 |
| SD-05 | `.qbakz` 分块压缩与解压 | `CompressionArchive`、`CompressionStrategyFactory` |
| SD-06 | `.qbakze` 分块加密与解密 | `EncryptionArchive`、`EncryptionStrategyFactory`、libsodium |
| SD-07 | 备份恢复主流程 | `BackupEngine`、清单、档案模块、Windows 文件系统 |
| SD-08 | 符号链接按需提权恢复 | `BackupEngine`、`WindowsLinkHelper`、Windows UAC |
| SD-09 | 定时备份调度 | `QTimer`、`AutomaticBackupService`、任务队列 |
| SD-10 | 实时备份监听、合并与重试 | `DirectoryChangeMonitor`、`AutomaticBackupService`、任务队列 |
| SD-11 | 自动任务队列与版本保留 | `AutomaticBackupService`、`BackupManager`、`BackupRetentionManager` |
| SD-12 | 系统托盘与退出 | `MainWindow`、`QSystemTrayIcon`、`AutomaticBackupService` |

## 2. SD-01 应用启动与自动服务初始化

程序启动时首先识别自己是否作为符号链接提权辅助进程运行。普通启动随后获取单实例锁，创建主窗口并启动自动备份服务。

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant App as main()
    participant Qt as QApplication
    participant LinkHelper as WindowsLinkHelper
    participant Guard as SingleInstanceGuard
    participant Window as MainWindow
    participant Auto as AutomaticBackupService
    participant Store as AutomationConfigStore
    participant Monitor as DirectoryChangeMonitor

    App->>Qt: 创建应用并设置组织名、应用名
    App->>Qt: 加载字体和 theme.qss
    App->>LinkHelper: handleCommandLine(arguments)

    alt 当前进程是提权 helper
        LinkHelper->>LinkHelper: 校验参数并创建符号链接
        LinkHelper-->>App: 返回 helper 退出码
        App-->>Qt: 结束辅助进程
    else 正常启动
        App->>Guard: tryAcquire()
        alt 已有 Aegis 实例
            Guard-->>App: AlreadyRunning
            App-->>User: 提示从系统托盘打开现有窗口
            App-->>Qt: 退出新实例
        else 成功获得锁
            Guard-->>App: Acquired
            App->>Window: 创建 MainWindow
            Window->>Auto: 创建并连接状态、进度和日志信号
            Window->>Auto: start()
            Auto->>Store: load(scheduledTasks, realtimeTasks)
            alt 配置有效
                Store-->>Auto: 返回任务列表
                Auto->>Auto: normalizeLoadedTasks()
            else 配置损坏或版本不支持
                Store-->>Auto: 返回错误
                Auto-->>Window: logMessage(配置加载失败)
                Auto->>Auto: 清空无效任务列表
            end
            Auto->>Auto: 启动 15 秒计划定时器
            Auto->>Auto: 启动 30 秒监听健康定时器
            Auto->>Monitor: 为可用实时任务建立监听
            Auto->>Auto: 恢复持久化重试并检查到期任务
            App->>Window: show()
            Window-->>User: 显示主界面
        end
    end
```

## 3. SD-02 自动任务配置维护

定时任务和实时任务共用一个 `automation.json`。保存前由服务层验证字段，写入失败时恢复修改前的内存任务列表。

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant Page as AutomationPage
    participant Auto as AutomaticBackupService
    participant Store as AutomationConfigStore
    participant File as QSaveFile
    participant Monitor as DirectoryChangeMonitor

    User->>Page: 新建或编辑任务
    Page->>Page: 收集名称、路径、输出和调度参数

    alt 保存定时任务
        Page->>Auto: saveScheduledTask(task)
        Auto->>Auto: validateScheduledDefinition(task)
        alt 配置有效
            Auto->>Auto: 生成任务 ID 并计算 nextRun
        else 配置无效
            Auto-->>Page: 返回字段错误
            Page-->>User: 显示错误对话框
        end
    else 保存实时任务
        Page->>Auto: saveRealtimeTask(task)
        Auto->>Auto: validateRealtimeDefinition(task)
        alt 配置有效
            Auto->>Auto: 生成任务 ID 并保留重试状态
        else 配置无效
            Auto-->>Page: 返回字段错误
            Page-->>User: 显示错误对话框
        end
    end

    opt 配置验证通过
        Auto->>Store: save(scheduledTasks, realtimeTasks)
        Store->>File: 写入版本化 JSON
        alt commit 成功
            File-->>Store: 成功
            Store-->>Auto: 持久化成功
            opt 实时任务且服务已启动
                Auto->>Monitor: 创建、停止或刷新监听器
            end
            Auto-->>Page: tasksChanged()
            Page->>Page: 刷新列表、摘要和状态
        else 写入或 commit 失败
            File-->>Store: 错误
            Store-->>Auto: 持久化失败
            Auto->>Auto: 恢复修改前任务列表
            Auto-->>Page: 返回保存错误
            Page-->>User: 显示错误对话框
        end
    end
```

说明：自动任务只允许目录、`.qbak` 和 `.qbakz` 输出。由于 `automation.json` 不保存密码，服务层会拒绝 `.qbakze` 自动任务。

## 4. SD-03 通用异步任务执行

手动备份、手动恢复和自动备份最终都通过 `BackupManager` 启动工作线程。同一时刻只允许一个核心任务运行。

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant UI as MainWindow 或 AutomaticBackupService
    participant Manager as BackupManager
    participant Worker as QThread
    participant Engine as BackupEngine
    participant View as 进度、日志和状态

    User->>UI: 启动备份或恢复
    UI->>UI: 校验输入和运行条件

    opt 手动加密备份或加密包恢复
        UI-->>User: 请求密码
        User-->>UI: 输入密码或取消
    end

    UI->>Manager: startBackup(config) 或 startRestore(config)
    alt 当前已有任务
        Manager-->>UI: false
        Manager-->>View: logMessage(当前已有任务在运行)
    else 管理器空闲
        Manager->>Worker: QThread::create(task)
        Manager-->>View: runningChanged(true)
        Worker->>Engine: 创建引擎并注册回调
        alt 备份
            Worker->>Engine: backupDirectory(config)
        else 恢复
            Worker->>Engine: restoreDirectory(config)
        end

        loop 任务处理中
            Engine-->>Manager: progressChanged(percent)
            Engine-->>Manager: logMessage(message)
            Manager-->>View: 更新独立进度、流水线和日志
        end

        Engine-->>Worker: OperationResult
        Worker->>Worker: 清零配置中的密码副本
        Worker-->>Manager: taskFinished(result)
        Manager-->>View: 显示结果和最终状态
        Worker-->>Manager: QThread::finished
        Manager->>Manager: 清理线程指针
        Manager-->>View: runningChanged(false)
    end
```

## 5. SD-04 手动备份主流程

`BackupEngine::backupDirectory` 根据 `BackupConfig::OutputMode` 决定最终输出。打包、压缩和加密模式会先在临时目录生成标准目录备份，再逐步转换为目标档案。

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant Window as MainWindow
    participant Manager as BackupManager
    participant Engine as BackupEngine
    participant Scanner as FileScanner
    participant Manifest as BackupManifest
    participant FS as Windows 文件系统
    participant Package as BackupArchive
    participant Compress as CompressionArchive
    participant Encrypt as EncryptionArchive

    User->>Window: 选择源、目标、筛选和输出方式
    User->>Window: 点击开始备份
    Window->>Manager: startBackup(config)
    Manager->>Engine: backupDirectory(config)
    Engine->>Engine: 校验源、目标和递归路径风险

    alt 目录模式
        Engine->>FS: 创建时间戳备份目录
    else qbak、qbakz 或 qbakze
        Engine->>FS: 创建 QTemporaryDir
        Engine->>FS: 在临时目录创建目录备份
    end

    Engine->>Scanner: scan(sourcePath, filter)
    Scanner->>FS: 遍历普通文件、目录和重解析点
    Scanner-->>Engine: files、directories、links、hardLinks

    loop 复制普通文件
        Engine->>FS: 读取源文件并写入 files 目录
        Engine->>Engine: 增量计算 SHA-256
        Engine->>Manifest: addFile(metadata, hash)
    end
    loop 记录目录和链接
        Engine->>Manifest: addDirectory、addLink、addHardLink
    end
    Engine->>Manifest: saveTo(manifest.json)

    alt 输出目录备份
        Engine-->>Manager: 返回备份目录
    else 输出 qbak
        Engine->>Package: createFromDirectory(tempBackup, qbak)
        Package-->>Engine: qbak 已提交
    else 输出 qbakz
        Engine->>Package: createFromDirectory(tempBackup, tempQbak)
        Engine->>Compress: compressFile(tempQbak, qbakz, algorithm)
        Compress-->>Engine: qbakz 已提交
    else 输出 qbakze
        Engine->>Package: createFromDirectory(tempBackup, tempQbak)
        Engine->>Compress: compressFile(tempQbak, tempQbakz, algorithm)
        Engine->>Encrypt: encryptFile(tempQbakz, qbakze, password, algorithm)
        Encrypt-->>Engine: qbakze 已提交
    end

    Engine-->>Manager: 返回成功、输出路径和条目统计
    Manager-->>Window: taskFinished()
    Window-->>User: 显示结果对话框
```

## 6. SD-05 `.qbakz` 分块压缩与解压

压缩策略仍以单块 `QByteArray` 为输入，`CompressionArchive` 负责容器、分块、进度、Raw 回退和整体完整性校验。

```mermaid
sequenceDiagram
    autonumber
    participant Engine as BackupEngine
    participant Archive as CompressionArchive
    participant Factory as CompressionStrategyFactory
    participant Strategy as CompressionStrategy
    participant Source as 源 qbak 文件
    participant Target as QSaveFile
    participant Hash as SHA-256

    alt 压缩
        Engine->>Archive: compressFile(qbak, qbakz, algorithm)
        Archive->>Factory: create(algorithm)
        Factory-->>Archive: strategy
        Archive->>Source: 打开并读取文件大小
        Archive->>Target: 打开临时输出并写入 QBAKZ002 头

        loop 每次读取最多 4 MiB
            Archive->>Source: read(blockSize)
            Archive->>Hash: addData(rawBlock)
            Archive->>Strategy: compress(rawBlock)
            Strategy-->>Archive: compressedBlock
            alt 压缩结果更小
                Archive->>Target: 写入 Compressed 元数据和载荷
            else 压缩无收益
                Archive->>Target: 写入 Raw 元数据和原始块
            end
            Archive-->>Engine: progress(processedBytes, totalBytes)
        end

        Archive->>Target: 写入尾部标记和原始 SHA-256
        Archive->>Target: commit()
        Target-->>Engine: 成功或写入错误
    else 解压
        Engine->>Archive: decompressFile(qbakz, qbak)
        Archive->>Archive: 校验魔数、版本、算法和块边界
        Archive->>Factory: create(algorithm)
        Factory-->>Archive: strategy
        Archive->>Target: 打开临时解压输出

        loop 逐块读取
            Archive->>Source: 读取模式、大小和载荷
            alt Raw 块
                Archive->>Archive: 直接使用存储载荷
            else Compressed 块
                Archive->>Strategy: decompress(storedBlock, rawSize)
                Strategy-->>Archive: rawBlock
            end
            Archive->>Hash: addData(rawBlock)
            Archive->>Target: write(rawBlock)
        end

        Archive->>Archive: 校验总大小和整体 SHA-256
        alt 校验通过
            Archive->>Target: commit()
        else 档案损坏或截断
            Archive->>Target: cancelWriting()
            Archive-->>Engine: 返回错误
        end
    end
```

## 7. SD-06 `.qbakze` 分块加密与解密

三种加密算法通过同一策略接口工作。文件头不加密，但作为 AEAD Associated Data 参与认证，因此头部被修改后无法通过解密认证。

```mermaid
sequenceDiagram
    autonumber
    participant Engine as BackupEngine
    participant Archive as EncryptionArchive
    participant Factory as EncryptionStrategyFactory
    participant Strategy as EncryptionStrategy
    participant Sodium as libsodium
    participant Source as 源文件
    participant Target as QSaveFile

    alt 加密 qbakz
        Engine->>Archive: encryptFile(qbakz, qbakze, password, algorithm)
        Archive->>Sodium: sodium_init()
        Archive->>Factory: create(algorithm)
        Factory->>Sodium: 检查 CPU 算法能力
        Factory-->>Archive: strategy 或能力错误
        Archive->>Sodium: randombytes_buf(salt, nonce)
        Archive->>Sodium: crypto_pwhash(password, salt, Argon2id)
        Sodium-->>Archive: 派生密钥
        Archive->>Archive: 生成并序列化认证头部
        Archive->>Target: 写入 QBAKZE01 头部

        loop 每次读取最多 1 MiB
            Archive->>Source: read(payload)
            Archive->>Archive: 添加块索引、大小和结束标记
            Archive->>Strategy: encrypt(plainChunk, headerAAD, key, nonce)
            Strategy->>Sodium: 调用所选 AEAD
            Sodium-->>Strategy: cipherText 和 MAC
            Strategy-->>Archive: encryptedChunk
            Archive->>Target: 写入密文块
            Archive-->>Engine: progress(processedBytes, totalBytes)
        end

        Archive->>Target: commit()
        Archive->>Sodium: sodium_memzero(derivedKey)
    else 解密 qbakze
        Engine->>Archive: decryptFile(qbakze, qbakz, password)
        Archive->>Archive: 读取并校验固定头部字段
        Archive->>Archive: 在 KDF 前校验 opsLimit 和 memLimit
        alt 头部参数不符合当前格式
            Archive-->>Engine: 快速失败，不执行高成本 KDF
        else 头部参数有效
            Archive->>Factory: create(header.algorithm)
            Factory-->>Archive: strategy 或能力错误
            Archive->>Sodium: crypto_pwhash(password, salt, Argon2id)
            Sodium-->>Archive: 派生密钥
            Archive->>Target: 打开临时明文输出

            loop 逐个密文块
                Archive->>Strategy: decrypt(cipherChunk, headerAAD, key, nonce)
                Strategy->>Sodium: 验证 AEAD 并解密
                alt 密码正确且认证通过
                    Sodium-->>Archive: plainChunk
                    Archive->>Archive: 校验块索引、大小和结束标记
                    Archive->>Target: 写入 payload
                else 密码错误、篡改或截断
                    Sodium-->>Archive: 认证失败
                    Archive->>Target: cancelWriting()
                    Archive-->>Engine: 返回解密失败
                end
            end

            Archive->>Target: commit()
            Archive->>Sodium: sodium_memzero(derivedKey)
        end
    end
```

## 8. SD-07 备份恢复主流程

恢复流程先把档案逐级转换为标准目录备份，再读取清单进行完整性和路径预检。硬链接源一致性检查在创建恢复目标目录之前执行。

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant Window as MainWindow
    participant Manager as BackupManager
    participant Engine as BackupEngine
    participant Encrypt as EncryptionArchive
    participant Compress as CompressionArchive
    participant Package as BackupArchive
    participant Manifest as BackupManifest
    participant FS as Windows 文件系统
    participant LinkHelper as WindowsLinkHelper

    User->>Window: 选择备份集、恢复目录和覆盖策略
    opt 选择 qbakze
        Window-->>User: 请求解密密码
        User-->>Window: 输入密码
    end
    Window->>Manager: startRestore(config)
    Manager->>Engine: restoreDirectory(config)

    alt 输入 qbakze
        Engine->>Encrypt: decryptFile(qbakze, tempQbakz, password)
        Engine->>Compress: decompressFile(tempQbakz, tempQbak)
        Engine->>Package: extractToDirectory(tempQbak, tempBackupDir)
    else 输入 qbakz
        Engine->>Compress: decompressFile(qbakz, tempQbak)
        Engine->>Package: extractToDirectory(tempQbak, tempBackupDir)
    else 输入 qbak
        Engine->>Package: extractToDirectory(qbak, tempBackupDir)
    else 输入目录备份
        Engine->>Engine: 直接使用所选备份目录
    end

    Engine->>Manifest: loadFrom(manifest.json)
    Manifest-->>Engine: files、directories、links、hardLinks
    Engine->>Engine: 校验清单路径和备份文件 SHA-256
    Engine->>FS: 检查恢复路径父目录中的重解析点

    opt 不覆盖且目标已有硬链接源
        Engine->>FS: 计算已有源文件 SHA-256
        alt 与清单不一致
            Engine-->>Manager: 预检失败，尚未创建恢复目录
        else 一致
            Engine->>Engine: 标记为可用硬链接源
        end
    end

    Engine->>FS: 创建恢复根目录和清单目录
    loop 恢复普通文件
        Engine->>FS: 写入临时文件并增量计算 SHA-256
        alt 校验通过
            Engine->>FS: commit 到目标路径
        else 校验失败
            Engine->>FS: 删除临时输出
            Engine-->>Manager: 返回文件校验错误
        end
    end

    loop 恢复硬链接
        Engine->>FS: CreateHardLinkW(source, target)
    end
    loop 恢复符号链接
        Engine->>Engine: 内部目标重定向或保留外部目标
        Engine->>LinkHelper: createLink 或按需请求提权
    end

    Engine-->>Manager: 返回恢复和跳过数量
    Manager-->>Window: taskFinished()
    Window-->>User: 显示结果
```

## 9. SD-08 符号链接按需提权恢复

程序默认按普通权限启动。只有 `CreateSymbolicLinkW` 返回权限不足时，才通过 `runas` 启动同一可执行文件作为隐藏辅助进程。

```mermaid
sequenceDiagram
    autonumber
    participant Engine as BackupEngine
    participant WinAPI as CreateSymbolicLinkW
    participant Helper as WindowsLinkHelper
    participant Shell as ShellExecuteExW
    actor UAC as Windows UAC
    participant Elevated as Aegis helper 进程
    participant ErrorFile as 临时错误文件

    Engine->>Engine: 解析内部或外部链接目标
    Engine->>WinAPI: CreateSymbolicLinkW(ALLOW_UNPRIVILEGED_CREATE)

    alt 当前权限允许
        WinAPI-->>Engine: 创建成功
    else ERROR_PRIVILEGE_NOT_HELD
        WinAPI-->>Engine: 权限不足
        Engine->>Helper: createLinkWithElevation(link, target, isDir)
        Helper->>Helper: 构造 helper 参数和唯一错误文件路径
        Helper->>Shell: runas(appPath, parameters)

        alt 用户取消或 runas 启动失败
            Shell-->>Helper: ERROR_CANCELLED 或系统错误
            Helper-->>Engine: 返回授权失败说明
        else Windows 允许提权
            Shell->>UAC: 按系统策略请求授权
            Note over UAC,Elevated: UAC 策略也可能直接提升而不显示确认框
            UAC->>Elevated: 启动隐藏 helper 进程
            Elevated->>Helper: handleCommandLine(arguments)
            Elevated->>WinAPI: CreateSymbolicLinkW(link, target)
            alt helper 创建成功
                WinAPI-->>Elevated: success
                Elevated-->>Helper: 退出码 success
                Helper->>ErrorFile: 删除临时文件
                Helper-->>Engine: 创建成功
            else helper 创建失败
                WinAPI-->>Elevated: Windows 错误
                Elevated->>ErrorFile: 写入详细错误
                Elevated-->>Helper: 退出码 failed
                Helper->>ErrorFile: 读取并删除错误文件
                Helper-->>Engine: 返回详细错误
            end
        end
    else 其他 Windows 错误
        WinAPI-->>Engine: 返回错误码
        Engine->>Engine: 转换为可读错误信息
    end
```

## 10. SD-09 定时备份调度

定时任务支持按间隔、每日和每周。调度器每 15 秒检查运行条件和 `nextRun`，源路径暂时不可用时保持任务定义并继续等待。

```mermaid
sequenceDiagram
    autonumber
    actor Clock as 系统时钟
    participant Timer as 计划 QTimer
    participant Auto as AutomaticBackupService
    participant Store as AutomationConfigStore
    participant Queue as 自动任务队列
    participant Manager as BackupManager
    participant Retention as BackupRetentionManager
    participant Page as AutomationPage 或状态标签

    loop 每 15 秒
        Clock->>Timer: timeout
        Timer->>Auto: evaluateSchedules()
        Auto->>Auto: 遍历已启用定时任务
        Auto->>Auto: validateScheduledDefinition(task)
        Auto->>Auto: checkRuntimeReadiness(config)

        alt 配置无效
            Auto-->>Page: 状态为配置无效
        else 源或目标暂不可用
            Auto-->>Page: 等待运行条件恢复并显示检查周期
        else nextRun 尚未初始化
            Auto->>Auto: calculateNextRun(task, now)
            Auto->>Store: 保存 nextRun
            Auto-->>Page: 等待下次执行
        else 尚未到期
            Auto-->>Page: 等待下次执行
        else 已到期
            Auto->>Queue: enqueueScheduledTask(task)
            Queue->>Queue: 使用 S:taskId 去重
            Auto->>Auto: 计算新的 nextRun
            Auto->>Store: 原子保存任务状态
        end
    end

    opt 队列中存在任务且管理器空闲
        Queue->>Auto: processQueue()
        Auto->>Retention: taskOutputRoot(targetRoot, taskId)
        Retention-->>Auto: 受管输出目录
        Auto->>Manager: startBackup(config, requestId, retentionOptions)
        Manager-->>Auto: progressChanged(requestId, percent)
        Auto-->>Page: 更新任务进度和状态
        Manager-->>Auto: taskFinished(success, result, warning)
        Auto->>Store: 保存 lastRun 和 lastStatus
        Auto-->>Page: 显示成功、失败或清理警告
    end
```

## 11. SD-10 实时备份监听、合并与重试

实时任务由 Windows 目录变化通知触发。防抖负责合并连续事件，冷却时间限制最短触发间隔，健康定时器负责恢复失效监听。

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
    participant Store as AutomationConfigStore
    participant Page as AutomationPage 或状态标签

    Auto->>Monitor: start(sourceDirectory)
    Monitor->>FS: ReadDirectoryChangesW(overlapped)

    alt 成功建立监听
        Monitor-->>Auto: 正在监听
    else 源不可用或打开失败
        Monitor-->>Auto: monitoringError(message)
        Auto-->>Page: 等待备份源恢复
    end

    loop 文件系统发生变化
        FS-->>Monitor: changeEvent
        Monitor-->>Auto: sourceChanged()
        Auto->>Auto: dirty = true
        Auto->>Auto: 计算 max(debounce, remainingCooldown)
        Auto->>Debounce: start(delay)
        Auto-->>Page: 检测到变化，等待合并

        opt 防抖期间再次变化
            FS-->>Monitor: changeEvent
            Monitor-->>Auto: sourceChanged()
            Auto->>Debounce: 重新开始计时
        end

        Debounce-->>Auto: timeout
        Auto->>Auto: dirty = false，记录 lastQueued
        Auto->>Queue: enqueueRealtimeTask(task)
        Queue->>Queue: 使用 R:taskId 去重

        alt 相同实时任务正在执行
            Queue->>Queue: 记录 retriggerKey
        else 可进入队列
            Queue-->>Page: 状态为已排队
        end
    end

    opt 管理器空闲且队列非空
        Auto->>Manager: startBackup(config, requestId, retentionOptions)
        Manager-->>Auto: taskFinished(success, result)
        alt 成功
            Auto->>Auto: clearRealtimeRetry(taskId)
            Auto->>Store: 保存 lastRun 和成功状态
            opt 运行期间又发生变化
                Auto->>Queue: 再次 enqueueRealtimeTask(task)
            end
        else 失败
            Auto->>Auto: retryAttempt += 1
            Auto->>Auto: 选择 5、30、120 或 600 秒退避
            Auto->>Store: 保存 retryPending 和 nextRetry
            Auto->>Retry: start(delay)
            Retry-->>Auto: timeout
            Auto->>Auto: 重新检查源和目标
            Auto->>Queue: 重新入队或继续退避
        end
    end

    loop 每 30 秒健康检查
        Auto->>Monitor: refreshRealtimeWatchers()
        alt 监听器失效且源已恢复
            Auto->>Monitor: 重新 start(sourceDirectory)
        else 仍不可用
            Auto-->>Page: 保持等待状态
        end
    end
```

## 12. SD-11 自动任务队列与版本保留

定时任务和实时任务共用一个串行队列。`BackupManager` 忙碌时不启动第二个工作线程，成功完成后再执行版本清理。

```mermaid
sequenceDiagram
    autonumber
    participant Trigger as 定时器、目录变化或立即运行
    participant Auto as AutomaticBackupService
    participant Queue as QQueue PendingJob
    participant Manager as BackupManager
    participant Engine as BackupEngine
    participant Retention as BackupRetentionManager
    participant Store as AutomationConfigStore

    Trigger->>Auto: 请求执行 taskId
    Auto->>Auto: 生成 requestId 和去重 key

    alt key 已在等待队列
        Auto-->>Trigger: 拒绝重复入队
    else 相同实时任务正在执行
        Auto->>Auto: 保存 retriggerKey
    else 可入队
        Auto->>Queue: enqueue(job)
        Auto->>Auto: setTaskStatus(Queued)
    end

    Auto->>Auto: processQueue()
    alt 服务未启动、管理器忙或队列为空
        Auto-->>Queue: 暂不取出任务
    else 可以执行
        Auto->>Queue: dequeue()
        Auto->>Auto: 再次检查运行条件
        Auto->>Retention: 计算 AegisAuto/taskId 输出目录
        Auto->>Manager: startBackup(job.config, requestId, options)
        Manager->>Engine: 在 QThread 中执行完整备份
        Engine-->>Manager: OperationResult

        alt 备份成功且启用保留策略
            Manager->>Retention: cleanup(taskRoot, maxVersions)
            alt 清理成功
                Retention-->>Manager: success
            else 清理失败
                Retention-->>Manager: postProcessingWarning
            end
        end

        Manager-->>Auto: taskFinished(requestId, success, warning)
        Auto->>Store: 保存 lastRun、lastStatus 或重试状态
        Auto->>Auto: 清除 activeJob
        Auto->>Auto: processQueue() 执行下一个任务
    end
```

## 13. SD-12 系统托盘与退出

关闭主窗口不等于退出程序。只要托盘可用，自动任务会继续运行；只有托盘“退出”命令才会停止服务并结束应用。

```mermaid
sequenceDiagram
    autonumber
    actor User as 用户
    participant Window as MainWindow
    participant Tray as QSystemTrayIcon
    participant Stack as QStackedWidget
    participant Auto as AutomaticBackupService
    participant App as QApplication

    User->>Window: 关闭主窗口
    Window->>Tray: 检查托盘是否可见
    alt 托盘可用且未显式退出
        Window->>Window: ignore(closeEvent) 并 hide()
        opt 首次隐藏
            Window->>Tray: showMessage(自动任务继续运行)
        end
        Note over Auto: 定时器、监听器和任务队列继续工作
    else 托盘不可用或允许退出
        Window->>App: 按普通关闭流程处理
    end

    alt 单击或双击托盘图标
        User->>Tray: activated()
        Tray->>Window: showNormal、raise、activateWindow
    else 选择文件备份或备份恢复
        User->>Tray: 选择功能菜单
        Tray->>Stack: switchPage(0 或 1)
        Tray->>Window: 显示并激活
    else 选择定时备份或实时备份
        User->>Tray: 选择自动任务菜单
        Tray->>Stack: switchPage(3)
        Tray->>Window: showScheduledTab 或 showRealtimeTab
        Tray->>Window: 显示并激活
    else 选择退出
        User->>Tray: 退出
        Tray->>Window: allowClose = true
        Window->>Auto: stop()
        Auto->>Auto: 停止定时器、监听器、重试和等待队列
        Window->>App: quit()
    end
```

## 14. 图与代码对应关系

| 时序图 | 主要源文件 |
| --- | --- |
| SD-01 | `code/src/main.cpp`、`code/src/gui/MainWindow.cpp`、`code/src/service/SingleInstanceGuard.cpp` |
| SD-02 | `code/src/gui/AutomationPage.cpp`、`code/src/service/AutomationConfigStore.cpp` |
| SD-03 | `code/src/service/BackupManager.cpp` |
| SD-04、SD-07 | `code/src/core/BackupEngine.cpp`、`FileScanner.cpp`、`BackupManifest.cpp`、`BackupArchive.cpp` |
| SD-05 | `code/src/core/CompressionArchive.cpp`、`CompressionStrategy.cpp` |
| SD-06 | `code/src/core/EncryptionStrategy.cpp` |
| SD-08 | `code/src/core/WindowsLinkHelper.cpp`、`BackupEngine.cpp` |
| SD-09 至 SD-11 | `code/src/service/AutomaticBackupService.cpp`、`BackupRetentionManager.cpp`、`DirectoryChangeMonitor.cpp` |
| SD-12 | `code/src/gui/MainWindow.cpp` |

## 15. 报告使用建议

系统设计报告正文建议优先放置以下时序图：

1. SD-04 手动备份主流程；
2. SD-07 备份恢复主流程；
3. SD-09 定时备份调度；
4. SD-10 实时备份监听、合并与重试；
5. SD-08 符号链接按需提权恢复。

SD-01、SD-02、SD-05、SD-06、SD-11 和 SD-12 可以放入详细设计章节或附录。这样既能展示系统核心业务，也不会让正文被过多内部细节打断。
