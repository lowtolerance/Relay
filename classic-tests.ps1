[CmdletBinding()]
param([string]$Sdk = '', [switch]$DeferWindow)
if (!$Sdk) { $Sdk = Join-Path $PSScriptRoot '..\sdk' }
. "$PSScriptRoot\build.ps1" -Sdk $Sdk
& $cxx @opts -O2 -o build/taf-engine.exe tests/taf-engine.cpp @libs
if ($LASTEXITCODE) {throw 'TAF engine link failed'}
& .\build\taf-engine.exe
if ($LASTEXITCODE) {throw 'TAF engine check failed'}
& node --test tests/taf-ui.mjs
if ($LASTEXITCODE) {throw 'TAF view tests failed'}
$tests=@('hub','settings','replies','art_browser','session','board','live','qwk','script','discover','key_pair','tabs','gallery','preferences','websocket','receiver','dialogs','vault','ssh_key','import','large','recording','login','window','visual','device','vt','indexed','sound','emulation','rip','transfers','icons','midi','capture')
foreach ($case in $tests) {
 $objects = @('build/terminal.o')
 if ($case -in 'hub','window','live','board','session','tabs','dialogs') {$objects += @('build/network.o','build/renderer.o','build/relay.o')}
 if ($case -in 'gallery','art_browser') {$objects+=@('build/renderer.o','build/relay.o')}
 if ($case -eq 'preferences') {$objects=@('build/relay.o')}
 if ($case -eq 'key_pair') {$objects=@('build/network.o')}
 if ($case -in 'visual','capture') {$objects=@('build/renderer.o')}
 if ($case -in 'transfers','device') {$objects=@()}
 & $cxx @opts -DRELAY_TEST_ICON_VT -O1 -o "build/$case.exe" "tests/$case.cpp" @objects @libs
 if ($LASTEXITCODE) {throw "Link failed for $case"}
}
foreach ($case in $tests) {
 if ($case -in 'live','board','session','key_pair','receiver' -or ($DeferWindow -and $case -in 'hub','window','visual','device','capture','tabs','dialogs','vault','login','preferences','gallery')) {continue}
 $argsForCase=@()
 if ($case -eq 'vt') {$argsForCase+= "$PSScriptRoot\assets\bitmap.taf"}
 $scratch=New-Item -ItemType Directory -Path "$PSScriptRoot\build\check-$([guid]::NewGuid().ToString('N'))"
 Push-Location $scratch.FullName
 try {
   & "$PSScriptRoot\build\$case.exe" @argsForCase
   if ($LASTEXITCODE) {throw "Check failed for $case"}
 } finally { Pop-Location }
}

& $cxx @opts -O1 -o build/idx.exe tests/idx-native.cpp build/terminal.o build/network.o @libs
if ($LASTEXITCODE) { throw 'IDX driver link failed' }
& $cxx @opts -O1 -DRELAY_CONNECTIONS_TEST -o build/connections.exe tests/connections.cpp src/network.cpp @libs
if ($LASTEXITCODE) { throw 'Transport fixture link failed' }
foreach ($nodeCase in 'connections','idx-server','transports') {
 if ($nodeCase -eq "connections") { & node tests/connections.mjs build/connections.exe } else { & node "tests/$nodeCase.mjs" }
 if ($LASTEXITCODE) {throw "Check failed for $nodeCase"}
}
