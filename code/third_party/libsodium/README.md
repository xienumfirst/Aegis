# libsodium

This directory contains the Windows x64 MinGW package downloaded for this project.

Expected layout:

- `include/`: libsodium headers
- `lib/libsodium.dll.a`: MinGW import library
- `bin/libsodium-26.dll`: runtime DLL copied next to built executables by CMake

The backup encryption module currently uses Argon2id password-based key derivation
and XSalsa20-Poly1305 authenticated encryption through libsodium.
