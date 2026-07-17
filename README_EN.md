# Aegis

[简体中文](README.md)

![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C.svg)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52.svg)
![Platform](https://img.shields.io/badge/platform-Windows-0078D4.svg)
![Build](https://img.shields.io/badge/build-CMake-064F8C.svg)

Aegis is a local Windows backup application built with C++17 and Qt 6 Widgets. It is designed around three goals: creating verifiable backups, detecting damaged data, and restoring the original file structure. The application provides manual backup and restore, custom archives, block compression, authenticated encryption, scheduled backup, real-time directory monitoring, and email notifications.

The codebase separates the GUI, application services, and core backup logic. Compression and encryption use the Strategy pattern, while most business behavior is tested independently from the UI.

![Aegis backup page](GUIpicture/image%20copy.png)

## Features

### Manual backup and restore

- Back up one file or a complete directory while preserving recursive structure and empty directories.
- Filter files by extension, name keyword, minimum size, and maximum size.
- Record size, modification time, and SHA-256 in `manifest.json`, then verify data during restore.
- Detect and restore directory backups, `.qbak`, `.qbakz`, and `.qbakze` files.
- Choose between overwriting or skipping existing destination entries.
- Validate archive paths, relative paths, and Windows reparse points to reduce path traversal risks.

### Windows link handling

- Back up and restore file symlinks, directory symlinks, and NTFS hard links.
- If a symlink target is part of the backup set, the restored link points to the corresponding restored target.
- If the target is outside the backup set, the original external target is preserved.
- Members of the same backed-up hard-link group continue to share one underlying restored file.
- Windows `.lnk` shortcuts are treated as regular files.
- Symlink restoration can request a Windows UAC helper only when the current process lacks permission.

### Compression and encryption

| Area | Supported options | Implementation |
| --- | --- | --- |
| Compression | RLE, Huffman, Deflate, LZ4 | RLE and Huffman are implemented in the project; Deflate uses Qt; LZ4 uses vendored sources |
| Encryption | XChaCha20-Poly1305-IETF, AES-256-GCM, AEGIS-256 | libsodium-based AEAD strategies, exposed according to hardware capability |
| Key derivation | Argon2id | Derives keys from passwords using random salts and bounded KDF parameters |
| Integrity | SHA-256 and AEAD associated data | Detects corrupted content, wrong passwords, and modified encrypted headers or ciphertext |

Compressed archives are processed in 4 MiB blocks and encrypted archives in 1 MiB plaintext chunks. Large archives therefore do not have to be loaded into memory at once. A compression block that does not become smaller is stored in Raw mode to avoid unnecessary expansion.

### Automatic backup

- Scheduled tasks can run at fixed intervals, daily, or weekly.
- Real-time tasks use Windows directory change notifications and only back up after an observed change.
- Change debouncing, minimum backup intervals, retry backoff, and source recovery checks are supported.
- Each task has a retention limit; the oldest managed versions are removed after a successful run.
- Automatic task settings are atomically written to `automation.json`.
- Scheduled and real-time tasks keep running while the application is minimized to the system tray.
- A single-instance guard prevents multiple schedulers from executing the same tasks.

Automatic tasks currently produce directories, `.qbak`, or `.qbakz`. Encrypted automatic tasks are intentionally unavailable because unattended encryption requires secure long-term password custody, and Aegis never writes plaintext backup passwords to JSON.

### Email notifications

- Scheduled backups can send email on success, failure, or both.
- SMTP over SSL/TLS and STARTTLS are supported.
- libcurl uses Windows Schannel, so no separate OpenSSL installation or CA bundle is required.
- The SMTP authorization code is stored in Windows Credential Manager under `Aegis/SMTP`.
- `automation.json` contains only non-secret SMTP settings. The test recipient is a one-time field and is not persisted.

## Backup formats

| Output | Extension | Pipeline | Intended use |
| --- | --- | --- | --- |
| Directory backup | directory | scan -> copy -> manifest | Directly browsable backup |
| Package | `.qbak` | directory backup -> custom binary archive | Store a backup set as one file |
| Compressed package | `.qbakz` | `.qbak` -> block compression | Reduce compressible backup data |
| Encrypted package | `.qbakze` | `.qbakz` -> Argon2id -> chunked AEAD | Protect confidentiality and integrity |

Restore detects the input type and applies decryption, decompression, and extraction as needed before restoring regular files, hard links, and symlinks.

## Architecture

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

- **GUI layer:** input collection, task management, logs, progress, and tray interaction.
- **Service layer:** orchestration, worker threads, scheduling, monitoring, retention, and notifications.
- **Core layer:** scanning, manifests, copying, restoration, archiving, compression, encryption, and link handling.
- **Third-party layer:** vendored libsodium, libcurl, and LZ4 sources built by CMake.

See the [component diagram](out/charts/component/component.png) and [system design document](system_design.md) for more detail.

## Repository layout

```text
.
|- code/
|  |- CMakeLists.txt
|  |- src/
|  |  |- core/        # Backup, restore, archive, compression, encryption, and filesystem logic
|  |  |- service/     # Background work, automation, retention, and email notifications
|  |  `- gui/         # Qt Widgets UI
|  |- resources/      # QSS, icons, Qt resources, and the Windows manifest
|  |- tests/          # Qt Test suites and the manual SMTP diagnostic
|  `- third_party/    # libsodium, libcurl, and LZ4
|- charts/            # PlantUML sources
|- out/charts/        # Exported UML images
|- GUIpicture/        # UI screenshots
`- *.md               # Requirements, design, test, and boundary documents
```

## Build environment

The project targets 64-bit Windows and has been built and tested with:

- Windows 10/11
- Qt 6.11.1 with Core, Widgets, and Test
- CMake 3.31.1
- Ninja
- MinGW-w64 GCC 13.1.0

The declared minimum is CMake 3.16, a C++17 compiler, and Qt 6. A MinGW compiler matching the installed Qt kit is recommended.

All required third-party sources are already under `code/third_party/`. A normal build does not require separate installations of libsodium, libcurl, LZ4, or OpenSSL.

## Build and run

Run the following commands from the repository root and replace the Qt path with the local installation path:

```powershell
cmake -S code -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64"
cmake --build build --target code
./build/code.exe
```

When `windeployqt` is available, the post-build command automatically deploys the required Qt runtime files beside the executable.

Aegis runs as a normal user by default. To request administrator privileges on every launch, configure a separate build with:

```powershell
cmake -S code -B build-admin -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64" -DAEGIS_ELEVATE_ON_START=ON
```

This option is normally unnecessary because symlink restore can request UAC only when required.

## Tests

```powershell
cmake --build build --target all
ctest --test-dir build --output-on-failure
```

The project currently defines 16 automated test targets covering scanning, manifests, directory backups, archives, restore behavior, compression, encryption, automatic tasks, directory monitoring, retention, the single-instance guard, and email message construction.

### Manual SMTP diagnostic

The live SMTP test is excluded from the default build and CTest because running it sends a real email:

```powershell
Copy-Item code/tests/SmtpManualConfig.example.h code/tests/SmtpManualConfig.local.h
# Edit SmtpManualConfig.local.h with the test account, authorization code, and recipient.
cmake --build build --target smtp_manual_test
./build/smtp_manual_test.exe
```

`SmtpManualConfig.local.h` is ignored by Git. Never commit a real mailbox authorization code.

## Configuration and secrets

- Automatic tasks and non-secret SMTP settings: `%LOCALAPPDATA%/Aegis/Aegis/automation.json`
- SMTP authorization code: Windows Credential Manager target `Aegis/SMTP`
- Backup encryption password: held only for the current manual operation and never stored in automatic-task JSON

Before publishing logs, screenshots, or issues, check them for local paths, email addresses, and other personal information.

## Current limitations

- The current implementation is Windows-specific; link restoration depends on Windows APIs and NTFS capabilities.
- Automatic tasks require the Aegis process to remain running. Startup registration, a Windows service, and Task Scheduler integration are not implemented.
- Source files may still be modified by other applications during backup; Windows VSS snapshots are not integrated.
- ACLs, owners, alternate data streams, and complete NTFS security metadata are not fully preserved.
- A complete restore is not a globally transactional operation, although individual files and archive outputs use atomic commit behavior.
- Recompressing ZIP files, videos, images, and other already compressed data may produce little or no size reduction.
- Encryption passwords cannot be recovered. Losing the password makes a `.qbakze` archive unrecoverable.
- AES-256-GCM and AEGIS-256 availability depends on the target CPU; XChaCha20-Poly1305-IETF has broader compatibility.

See [software boundaries](software_boundaries.md) and the [restore strategy](restore_strategy.md) for the complete discussion.

## Documentation

- [Requirements analysis](requirements_analysis.md)
- [Functional requirements and use cases](functional_requirements.md)
- [System design](system_design.md)
- [Sequence diagrams](sequence_diagrams.md)
- [Test plan and results](test.md)
- [Restore strategy](restore_strategy.md)
- [Software boundaries](software_boundaries.md)
- [PlantUML diagram sources](charts/)

The detailed project documents and the application UI are currently written primarily in Simplified Chinese.

## Third-party components

| Component | Version | Purpose | License file |
| --- | --- | --- | --- |
| libsodium | 1.0.22 | Argon2id and AEAD encryption | `code/third_party/libsodium_stable/LICENSE` |
| libcurl | 8.21.0 | SMTP/SMTPS delivery | `code/third_party/libcurl/COPYING` |
| LZ4 | 1.10.0 | Fast lossless compression | `code/third_party/lz4/LICENSE` |

Qt is supplied by the local development environment and remains subject to its own licensing terms.

## License

This project is licensed under the [MIT License](LICENSE). You may use, copy, modify, merge, publish, and distribute the project in accordance with the license terms while retaining the copyright and permission notices.

Vendored third-party components are not covered by the project's MIT License and remain governed by the license files provided in their respective directories.
