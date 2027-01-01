# Run after classic-tests.ps1 with the same SDK and a local ssh2 module.
[CmdletBinding()]
param([string]$Sdk = '')
if (!$Sdk) { $Sdk = Join-Path $PSScriptRoot '..\sdk' }
$ErrorActionPreference='Stop'
Set-Location -LiteralPath $PSScriptRoot
if (!(Test-Path build/network.o)) { throw 'Run classic-tests.ps1 first' }
$cxx=Join-Path $Sdk 'llvm\bin\x86_64-w64-mingw32-clang++.exe'
& $cxx -std=c++20 -O1 -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00 -Isrc "-I$Sdk\ucrt64\include" -o build/pair.exe tests/pair.cpp build/network.o -static "-L$Sdk\ucrt64\lib" -lssh2 -lssl -lcrypto -lcrypt32 -lbcrypt -lz -lws2_32
if ($LASTEXITCODE) {throw 'Pair test build failed'}
& node tests/pair.mjs build/pair.exe
if ($LASTEXITCODE) {throw 'Pair tests failed'}
