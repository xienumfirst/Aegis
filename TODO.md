# TODO

## 压缩与大文件支持

### 1. qbakz 分块压缩（已完成）

`.qbakz` 已升级为不兼容旧格式的 V2 分块容器，魔数为 `QBAKZ002`。

当前实现：

- 每次读取 4 MB `.qbak` 数据，每块独立调用现有压缩策略。
- 每块记录原始大小、存储大小和存储模式。
- 压缩结果不小于原始块时直接使用 Raw 模式，避免不可压缩数据膨胀。
- 压缩和解压过程中增量计算 SHA-256，并在文件尾部校验完整原始数据。
- 使用 `QSaveFile`，压缩包损坏时不会提交不完整的解压输出。
- 总文件大小使用 `quint64`，内存只保存当前块及其压缩结果。

V2 格式：

```text
magic: QBAKZ002
version
algorithm
originalSize
blockSize
blockCount

block:
    mode (Compressed / Raw)
    rawSize
    storedSize
    payload

footerMagic: QZEND002
originalSha256
```

旧 `QBAKZ001` 整包压缩文件不再兼容。

### 2. LZ4 单块上限（已通过分块解决）

LZ4 策略继续使用：

```cpp
LZ4_compressBound()
LZ4_compress_default()
LZ4_decompress_safe()
```

由于每次传入 LZ4 的数据固定不超过 4 MB，不再受到接近 2 GB 的单块大小上限影响。

LZ4 Frame API 暂不需要引入。后续只有在需要跨块字典、更标准的 LZ4 Frame 互操作格式或直接基于 `QIODevice` 的流式策略时再考虑。

如果引入 LZ4 frame API，需要从 LZ4 源码中补充：

```text
lz4.c
lz4.h
lz4hc.c
lz4hc.h
lz4frame.c
lz4frame.h
lz4frame_static.h
xxhash.c
xxhash.h
LICENSE
```

### 3. 临时 qbak 默认生成在系统 Temp 目录

压缩备份流程当前是：

```text
源文件/目录 -> 临时目录备份 -> 临时 qbak -> 目标 qbakz
```

临时目录由 `QTemporaryDir` 创建，Windows 下默认位于：

```text
C:/Users/<User>/AppData/Local/Temp/
```

影响：

- 压缩大文件时，C 盘需要有足够空间。
- 如果程序正常结束，`QTemporaryDir` 会自动清理。
- 如果程序崩溃或被强制结束，临时目录可能残留。

建议方案：

- 后续可将临时目录创建在备份目标目录附近。
- 例如在目标目录下创建隐藏临时目录：

```text
<target>/.aegis_tmp_xxx/
```

这样可以减少 C 盘空间压力，也便于用户定位临时文件。

### 4. 后续流式改造路线

当前策略接口仍以单块 `QByteArray` 为核心：

```cpp
compress(inputBytes)
decompress(inputBytes)
```

外层 `CompressionArchive` 已负责分块读写，因此当前内存占用已经有界。后续如需消除临时 `.qbak`，可再升级为设备流接口：

```cpp
compressStream(inputDevice, outputDevice)
decompressStream(inputDevice, outputDevice)
```

后续顺序：

- 为 `BackupArchive` 增加面向 `QIODevice` 的打包输出，直接连接压缩器，消除临时 `.qbak`。
- 需要跨块压缩状态时，为 LZ4 接入 Frame API。
- Deflate 可改用 zlib 流式 API。
- Huffman 可选择两遍扫描全局频率表；当前继续使用块级 Huffman。

优先级建议：

1. 优化临时目录位置，减少 C 盘占用。
2. 评估打包、压缩、加密之间的 `QIODevice` 流式管线。
3. 最后考虑 LZ4 Frame / zlib / Zstd 等专业流式算法。
