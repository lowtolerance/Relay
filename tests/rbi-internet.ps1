# Run from a built Relay checkout with a matching Windows SDK.
# Use -BuildOnly before setting temporary connection variables. See rbi-internet.cpp.
[CmdletBinding()]
param([string]$Sdk='', [switch]$BuildOnly, [switch]$SkipBuild, [string]$OutputDir='')
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$exe = Join-Path $root 'build\rbi-internet.exe'
if (!$SkipBuild) {
    if (!$Sdk) { $Sdk = Join-Path $root '..\sdk' }
    $Sdk = [IO.Path]::GetFullPath($Sdk)
    $cxx = Join-Path $Sdk 'llvm\bin\x86_64-w64-mingw32-clang++.exe'
    $opts = @('-std=c++20','-O2','-DUNICODE','-D_UNICODE','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-Isrc','-idirafter',"$Sdk\quickjs","-I$Sdk\ucrt64\include",'-Wall','-Wextra','-Wno-missing-field-initializers')
    $libs = @('-static','-s','-Wl,--no-insert-timestamp',"-L$Sdk\ucrt64\lib",'-lxmp','-lopus','-lssh2','-lssl','-lcrypto','-lcrypt32','-lbcrypt','-lz','-lws2_32','-ld3d11','-ldxgi','-ld3dcompiler','-lgdi32','-luser32','-ldwmapi','-lshell32','-lcomdlg32','-lole32','-luuid','-lwinmm','-lcomctl32')
    $objects = @('build/terminal.o','build/network.o','build/renderer.o','build/relay.o')
    foreach ($unit in @('quickjs','libregexp','libunicode','dtoa','cutils')) { $libs += "build/js-$unit.o" }
    $libs += '-lwinpthread'
    Push-Location -LiteralPath $root
    try {
        & $cxx @opts tests/rbi-internet.cpp @objects @libs -o $exe
        if ($LASTEXITCODE) { throw 'Internet client build failed. Run build.ps1 first.' }
    } finally { Pop-Location }
}
if ($BuildOnly) { return }
if (!$OutputDir) { $OutputDir = Join-Path $root ('build\rbi-live-' + [guid]::NewGuid().ToString('N')) }
$profileDir = New-Item -ItemType Directory -Path $OutputDir
Write-Output "Test output $($profileDir.FullName)"
Push-Location -LiteralPath $profileDir.FullName
try {
    & $exe
    if ($LASTEXITCODE) { throw "RBI test exited with $LASTEXITCODE" }
} finally {
    Pop-Location
    Remove-Item -LiteralPath Env:RBI_PASSWORD -ErrorAction SilentlyContinue
}
