# TODO

## 压缩与大文件支持

### 1. qbakz 当前是整包内存压缩

当前 `CompressionArchive::compressFile()` 会先把完整 `.qbak` 文件读入内存，再调用压缩策略生成完整压缩结果，最后写出 `.qbakz`。

影响：

- 大文件备份会占用大量内存。
- 几 GB 以上文件可能导致内存不足。
- 当前实现更适合课程演示和中小文件，不适合几十 GB 级数据。

建议方案：

- 将 `.qbakz` 改为分块压缩格式。
- 每次读取固定大小块，例如 4 MB 或 8 MB。
- 每块独立压缩，并在 `.qbakz` 中记录块原始大小、压缩后大小和压缩数据。
- 解压时逐块还原为临时 `.qbak`，再走已有 qbak 解包还原流程。

推荐格式草案：

```text
magic
version
algorithm
originalSize
originalSha256
blockSize

block 1:
    rawSize
    compressedSize
    compressedData

block 2:
    rawSize
    compressedSize
    compressedData
...
```

### 2. LZ4 当前使用单块 block API

当前 LZ4 策略使用：

```cpp
LZ4_compressBound()
LZ4_compress_default()
LZ4_decompress_safe()
```

这是 LZ4 block API，单个输入块存在大小上限。接近或超过约 2 GB 的 `.qbak` 会导致 `LZ4_compressBound()` 返回失败。

已观察到的问题：

- 小于约 1.9 GB 的测试文件可以正常压缩和解压。
- 接近 2 GB 的 zip 文件生成 `.qbak` 后可能超过 LZ4 单块限制，从而报错：

```text
LZ4 计算压缩缓冲区大小失败。
```

建议方案：

- 短期：使用分块压缩，继续调用 LZ4 block API，但每块限制在 4 MB 或 8 MB。
- 中期：引入 LZ4 frame API，支持真正流式压缩。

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
<target>/.backupmaster_tmp_xxx/
```

这样可以减少 C 盘空间压力，也便于用户定位临时文件。

### 4. 压缩算法的流式改造路线

当前策略接口以 `QByteArray` 为核心：

```cpp
compress(inputBytes)
decompress(inputBytes)
```

后续可升级为流式接口：

```cpp
compressStream(inputDevice, outputDevice)
decompressStream(inputDevice, outputDevice)
```

改造建议：

- 第一阶段：实现 `.qbakz` 分块压缩，保留现有策略接口，每块单独调用策略。
- 第二阶段：为 LZ4 接入 frame API，实现真正流式压缩。
- 第三阶段：Deflate 改为 zlib 流式 API。
- 第四阶段：Huffman 可选择两遍扫描全局频率表，或使用块级 Huffman。

优先级建议：

1. 先实现 qbakz 分块压缩，解决大文件内存和 LZ4 单块限制。
2. 再优化临时目录位置，减少 C 盘占用。
3. 最后考虑 LZ4 frame / zlib / Zstd 等更专业的流式算法接入。

