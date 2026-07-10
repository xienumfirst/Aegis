# Aegis 用例图草案

以下内容基于 `code` 目录当前实现整理，适合直接在 StarUML 中拆分成总用例图和模块级用例图。

## 1. 系统总用例图

系统边界：`Aegis 数据备份系统`

主要参与者：

- 普通用户
- Windows 文件系统
- Windows 权限服务 / UAC

主要用例：

- 管理备份任务
- 执行数据备份
- 执行数据还原
- 查看任务日志
- 设置备份选项
- 校验备份完整性

建议关系：

- `执行数据备份` <<include>> `选择备份源`
- `执行数据备份` <<include>> `设置目标目录`
- `执行数据备份` <<include>> `选择备份输出格式`
- `执行数据备份` <<include>> `扫描文件`
- `执行数据备份` <<include>> `生成元数据清单`
- `执行数据还原` <<include>> `读取备份清单`
- `执行数据还原` <<include>> `校验文件哈希`

## 2. 备份功能用例图

对应实现：`BackupManager::startBackup`、`BackupEngine::backupDirectory`、`FileScanner`、`BackupManifest`、`BackupArchive`、`CompressionArchive`、`EncryptionArchive`

参与者：

- 用户
- Windows 文件系统
- Windows 权限服务

用例：

- 选择单个文件
- 选择文件夹
- 设置目标目录
- 设置文件筛选规则
- 选择目录备份
- 选择打包备份 `.qbak`
- 选择压缩备份 `.qbakz`
- 选择加密压缩备份 `.qbakze`
- 执行备份
- 扫描文件
- 生成元数据清单
- 计算文件哈希
- 保存目录信息
- 保存链接信息
- 保存硬链接信息

建议关系：

- `执行备份` <<include>> `扫描文件`
- `执行备份` <<include>> `生成元数据清单`
- `执行备份` <<include>> `计算文件哈希`
- `执行备份` <<include>> `保存目录信息`
- `执行备份` <<include>> `保存链接信息`
- `执行备份` <<include>> `保存硬链接信息`
- `设置文件筛选规则` <<extend>> `执行备份`
- `选择压缩备份 .qbakz` <<include>> `选择压缩算法`
- `选择加密压缩备份 .qbakze` <<include>> `输入加密密码`

## 3. 还原功能用例图

对应实现：`BackupManager::startRestore`、`BackupEngine::restoreDirectory`、`BackupManifest::loadFrom`、`BackupArchive::extractToDirectory`、`CompressionArchive::decompressFile`、`EncryptionArchive::decryptFile`

参与者：

- 用户
- Windows 文件系统
- Windows 权限服务

用例：

- 选择备份目录
- 选择 `.qbak` 备份包
- 选择 `.qbakz` 压缩包
- 选择 `.qbakze` 加密包
- 输入解密密码
- 选择还原目标目录
- 选择是否覆盖同名文件
- 执行还原
- 读取备份清单
- 校验文件哈希
- 恢复普通文件
- 恢复空目录
- 恢复符号链接
- 恢复硬链接

建议关系：

- `执行还原` <<include>> `读取备份清单`
- `执行还原` <<include>> `校验文件哈希`
- `执行还原` <<include>> `恢复普通文件`
- `执行还原` <<include>> `恢复空目录`
- `执行还原` <<include>> `恢复符号链接`
- `执行还原` <<include>> `恢复硬链接`
- `还原加密备份包` <<include>> `输入解密密码`
- `恢复符号链接` <<extend>> `请求管理员权限`

## 4. 打包、压缩、加密用例图

对应实现：`BackupArchive`、`CompressionStrategy`、`CompressionArchive`、`EncryptionStrategy`、`EncryptionArchive`

参与者：

- 用户
- 压缩模块
- 加密模块

用例：

- 选择备份格式
- 生成 `.qbak`
- 解包 `.qbak`
- 选择压缩算法
- RLE 压缩 / 解压
- Huffman 压缩 / 解压
- Deflate 压缩 / 解压
- LZ4 压缩 / 解压
- 选择加密算法
- 输入密码
- 派生密钥
- 加密备份包
- 解密备份包
- 校验加密包完整性

建议关系：

- `压缩备份包` <<include>> `选择压缩算法`
- `加密备份包` <<include>> `输入密码`
- `加密备份包` <<include>> `派生密钥`
- `解密备份包` <<include>> `输入密码`
- `校验加密包完整性` <<include>> `解密备份包`

## 5. 文件扫描与筛选用例图

对应实现：`FileScanner`

参与者：

- 用户
- Windows 文件系统

用例：

- 扫描目录
- 扫描单文件
- 递归扫描子目录
- 识别普通文件
- 识别空目录
- 识别符号链接
- 识别硬链接
- 按扩展名筛选
- 按文件名筛选
- 按文件大小筛选

建议关系：

- `扫描目录` <<include>> `递归扫描子目录`
- `扫描目录` <<include>> `识别普通文件`
- `扫描目录` <<include>> `识别空目录`
- `扫描目录` <<include>> `识别符号链接`
- `扫描目录` <<include>> `识别硬链接`
- `文件筛选` <<extend>> `扫描目录`

## 6. 日志与进度展示用例图

对应实现：`BackupManager` 的 `progressChanged`、`logMessage`、`taskFinished` 信号，以及 `MainWindow` 的日志页和进度条

参与者：

- 用户

用例：

- 查看备份日志
- 查看还原日志
- 查看任务进度
- 查看最近任务状态

## 7. 权限与特殊文件处理用例图

对应实现：`WindowsLinkHelper`、`BackupEngine::createLink`、`BackupEngine::createHardLink`

参与者：

- 用户
- Windows 权限服务
- Windows 文件系统

用例：

- 备份符号链接
- 备份硬链接
- 还原符号链接
- 还原硬链接
- 请求管理员权限
- 保留外部链接目标
- 重映射内部链接目标

建议关系：

- `还原符号链接` <<include>> `请求管理员权限`
- `还原硬链接` <<include>> `重映射内部链接目标`

## 8. 建议的最终出图顺序

如果篇幅允许，建议最终报告使用 5 张图：

1. 系统总用例图
2. 备份功能用例图
3. 还原功能用例图
4. 打包、压缩、加密用例图
5. 文件扫描与筛选用例图

如果篇幅有限，至少保留 3 张：

1. 系统总用例图
2. 备份功能用例图
3. 还原功能用例图

## 9. 与代码的对应关系

- `code/src/service/BackupManager.h`
- `code/src/core/BackupEngine.h`
- `code/src/core/FileScanner.h`
- `code/src/core/BackupManifest.h`
- `code/src/core/BackupArchive.h`
- `code/src/core/CompressionStrategy.h`
- `code/src/core/EncryptionStrategy.h`
- `code/src/core/WindowsLinkHelper.h`
- `code/src/gui/MainWindow.h`
