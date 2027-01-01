# Build dependencies only. Run from native with .\tests\win-deps.ps1 .
# Requires Windows x64, curl.exe, tar.exe and Node 24 or newer.
# Artifacts remain under ../sdk. No machine or user settings are changed.
[CmdletBinding()]
param([string]$SdkDirectory = '')
if (!$SdkDirectory) { $SdkDirectory = Join-Path $PSScriptRoot '..\..\sdk' }
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($SdkDirectory)
New-Item -ItemType Directory -Force -Path $root | Out-Null
$stage = Join-Path $root ('unpack-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null

function Fetch-RelayDependency([string]$url, [string]$hash) {
    $archive = Join-Path $root ([IO.Path]::GetFileName($url))
    if (!(Test-Path -LiteralPath $archive)) {
        $temporary = Join-Path $stage 'pending'
        & curl.exe --fail --location --silent --show-error --proto '=https' --retry 2 --connect-timeout 12 --max-time 180 --output $temporary $url
        if ($LASTEXITCODE) { throw "Download failed for $url" }
        if ((Get-FileHash -Algorithm SHA256 -LiteralPath $temporary).Hash -ne $hash) {
            throw "Digest mismatch for $url"
        }
        Move-Item -LiteralPath $temporary -Destination $archive
    } elseif ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ne $hash) {
        throw "Invalid cached download $archive"
    }
    return $archive
}

try {
    foreach ($folder in @('llvm','ucrt64','quickjs')) {
        if (Test-Path -LiteralPath (Join-Path $root $folder)) {
            throw "Choose a fresh SDK directory. The existing $folder folder is preserved."
        }
    }
    $version = 'llvm-mingw-20261215-ucrt-x86_64'
    $zip = Fetch-RelayDependency "https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/$version.zip" '3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797'
    & tar.exe -xf $zip -C $stage
    if ($LASTEXITCODE) { throw 'Failed to extract LLVM-MinGW' }
    $llvm = Join-Path $stage $version
    if (!(Test-Path -LiteralPath (Join-Path $llvm 'bin\x86_64-w64-mingw32-clang++.exe'))) {
        throw 'Unexpected LLVM-MinGW directory layout'
    }
    $jsArchive = Fetch-RelayDependency 'https://bellard.org/quickjs/quickjs-2025-09-13-2.tar.xz' '996c6b5018fc955ad4d06426d0e9cb713685a00c825aa5c0418bd53f7df8b0b4'
    $jsRoot = Join-Path $root 'quickjs'
    New-Item -ItemType Directory -Force -Path $jsRoot|Out-Null
    & tar.exe -xf $jsArchive -C $jsRoot --strip-components 1
    if ($LASTEXITCODE -or !(Test-Path (Join-Path $jsRoot 'quickjs.c'))) {throw 'QuickJS extraction failed'}
    $packages = [ordered]@{
        'zlib-1.4-4' = '4c26806eacae4ee27e93030f928bb941a98028a7d3c39d8cb7c898c654ddb4a5'
        'openssl-4.1.1-3' = '1359ca71bb15cabd8104a0421eaf88af72e3fbaec56c8789fcb28678908e9a12'
        'libssh2-1.11.1-4' = 'ee2cff90a12579e42cc3fd1362097f46b32b1f61b19a9137c70d4afe0251f3a9'
        'opus-1.6.1-2' = 'bb114bcf26225f50f874497ebfd6b8224fff2a20bda3f8ee45cd07ce5f02657b'
        'libxmp-4.7.4-1' = '04bbcc9a048c69a86d70632d50d0cd1eb0491ff2fe7a9e1630e114610849a656'
    }
    $decode = "const fs=require('node:fs'), z=require('node:zlib'); fs.writeFileSync(process.argv[2],z.zstdDecompressSync(fs.readFileSync(process.argv[1]),{maxOutputLength:268435456}));"
    foreach ($name in $packages.Keys) {
        $url = "https://repo.msys2.org/mingw/ucrt64/mingw-w64-ucrt-x86_64-${name}-any.pkg.tar.zst"
        $archive = Fetch-RelayDependency $url $packages[$name]
        $tar = Join-Path $stage "$name.tar"
        # Windows tar.exe does not consistently support Zstandard.
        & node -e $decode $archive $tar
        if ($LASTEXITCODE) { throw "Zstandard decode failed for $name. Node 24 or newer is needed." }
        & tar.exe -xf $tar -C $stage ucrt64
        if ($LASTEXITCODE) { throw "Extraction failed for $name" }
    }
    foreach ($file in @('libssh2.a','libcrypto.a','libssl.a','libz.a','libxmp.a','libopus.a')) {
        if (!(Test-Path -LiteralPath (Join-Path $stage "ucrt64\lib\$file"))) { throw "Missing $file" }
    }
    Move-Item -LiteralPath $llvm -Destination (Join-Path $root 'llvm')
    Move-Item -LiteralPath (Join-Path $stage 'ucrt64') -Destination (Join-Path $root 'ucrt64')
    Write-Host "Verified and extracted x64 build dependencies under $root"
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
