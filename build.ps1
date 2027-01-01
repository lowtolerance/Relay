[CmdletBinding()]
param([switch]$Test, [string]$Sdk = '')
if (!$Sdk) { $Sdk = Join-Path $PSScriptRoot '..\sdk' }
$ErrorActionPreference='Stop'
Set-Location -LiteralPath $PSScriptRoot
$Sdk = [IO.Path]::GetFullPath($Sdk)
$tool = Join-Path $Sdk 'llvm\bin\x86_64-w64-mingw32'
$cxx = "$tool-clang++.exe"
$opts=@('-std=c++20','-O3','-ffp-contract=off','-DUNICODE','-D_UNICODE','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-Isrc','-idirafter',"$Sdk\quickjs","-I$Sdk\ucrt64\include",'-Wall','-Wextra','-Wno-missing-field-initializers')
$libs=@('-static','-s','-Wl,--no-insert-timestamp',"-L$Sdk\ucrt64\lib",'-lxmp','-lopus','-lssh2','-lssl','-lcrypto','-lcrypt32','-lbcrypt','-lz','-lws2_32','-ld3d11','-ldxgi','-ld3dcompiler','-lgdi32','-luser32','-ldwmapi','-lshell32','-lcomdlg32','-lole32','-luuid','-lwinmm','-lcomctl32')
New-Item -ItemType Directory -Force -Path build|Out-Null
# QuickJS core only. No qjs launcher, std/os bindings or module loader.
foreach($unit in @('quickjs','libregexp','libunicode','dtoa','cutils')){
 & "$tool-clang.exe" -O2 -DNDEBUG -D_GNU_SOURCE -D__USE_MINGW_ANSI_STDIO '-DCONFIG_VERSION=\"2025-09-13\"' -c "$Sdk\quickjs\$unit.c" -o "build/js-$unit.o"
 if($LASTEXITCODE){throw "QuickJS compile failed $unit"}
 $libs+= "build/js-$unit.o"
}
$libs+= "-lwinpthread"
& "$tool-windres.exe" relay.rc build/relay.o
if($LASTEXITCODE){throw 'Resource compilation failed'}
foreach($unit in @('main','network','terminal','renderer')){
 & $cxx @opts -c "src/$unit.cpp" -o "build/$unit.o"
 if($LASTEXITCODE){throw "Compilation failed for $unit"}
}
& $cxx @opts -municode -mwindows -o build/TAF-Relay-Native.exe build/main.o build/network.o build/terminal.o build/renderer.o build/relay.o @libs
if($LASTEXITCODE){throw 'Application link failed'}
Get-FileHash -Algorithm SHA256 build/TAF-Relay-Native.exe|Select-Object -ExpandProperty Hash
if($Test){
 & $cxx @opts -o build/vt.exe tests/vt.cpp build/terminal.o @libs
 if($LASTEXITCODE){throw 'VT test link failed'}
 & .\build\vt.exe assets/bitmap.taf
 if($LASTEXITCODE){throw 'VT replay failed'}
 & $cxx @opts -o build/network.exe tests/network.cpp build/terminal.o build/network.o @libs
 if($LASTEXITCODE){throw 'Transport test link failed'}
 $work=Join-Path $PSScriptRoot ("build\check-"+[guid]::NewGuid().ToString("N"))
 New-Item -ItemType Directory -Path $work|Out-Null
 & $cxx @opts -o build/window.exe tests/window.cpp build/renderer.o build/terminal.o build/network.o build/relay.o @libs
 if($LASTEXITCODE){throw 'Window test link failed'}
 Push-Location $work
 try {
   & "$PSScriptRoot\build\window.exe"
   if($LASTEXITCODE){throw 'Window checks failed'}
 } finally { Pop-Location }
 & node tests/network.mjs build/network.exe build/window.exe $work
 if($LASTEXITCODE){throw 'Transport tests failed'}
 $p=Start-Process -FilePath "$PSScriptRoot\build\TAF-Relay-Native.exe" -WorkingDirectory $work -ArgumentList "--benchmark" -PassThru
 if(!$p.WaitForExit(55000)){$p.Kill();throw 'Benchmark timed out'}
 $p.Refresh()
 Get-Content -LiteralPath "$work\Relay-benchmark.txt"
 if($p.ExitCode){throw 'Native checks failed'}
}

