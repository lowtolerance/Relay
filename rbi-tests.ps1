# Run from the repository root after npm ci. See RBI.md for the two checkouts.
[CmdletBinding()]
param([string]$Sdk = '', [switch]$DeferWindow)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
if (!$Sdk) { $Sdk = Join-Path $PSScriptRoot '..\sdk' }
$before = (Get-FileHash rbi\engine.js).Hash
node rbi\build.mjs
if ($LASTEXITCODE -or $before -ne (Get-FileHash rbi\engine.js).Hash) { throw 'Unexpected generated engine. Review the TAF revision.' }
. "$PSScriptRoot\build.ps1" -Sdk $Sdk
node tests/rbi-opus.mjs
if ($LASTEXITCODE) { throw 'Opus fixture generation' }
node tests/rbi-cases.mjs
if ($LASTEXITCODE) { throw 'RBI fixture generation' }
foreach ($case in @('rbi','rbi_pcm','rbi-network','rbi-window')) {
    if ($DeferWindow -and $case -eq 'rbi-window') { continue }
    $objects = @('build/terminal.o')
    if ($case -in 'rbi-network','rbi-window') { $objects += 'build/network.o' }
    if ($case -eq 'rbi-window') { $objects += @('build/renderer.o','build/relay.o') }
    & $cxx @opts -O2 "tests/$case.cpp" @objects @libs -o "build/$case.exe"
    if ($LASTEXITCODE) { throw "Compile failed for $case" }
    if ($case -in 'rbi-network','rbi-window') {
        node "tests/$case.mjs"
    } else {
        & ".\build\$case.exe"
    }
    if ($LASTEXITCODE) { throw "Test failed for $case" }
}
# Scenes need a TAF-Retro checkout that holds experiments/n64-scene, and experiments/gamecube-scene for the last one.
if ($env:RELAY_SCENE_ROOT) {
    foreach ($case in @('mesh-scene','mesh-scene2','scene3')) {
        node "tests/$case.mjs"
        if ($LASTEXITCODE) { throw "Fixture generation failed for $case" }
        & $cxx @opts -O2 "tests/$case.cpp" build/terminal.o @libs -o "build/$case.exe"
        if ($LASTEXITCODE) { throw "Compile failed for $case" }
        & ".\build\$case.exe"
        if ($LASTEXITCODE) { throw "Test failed for $case" }
    }
}
