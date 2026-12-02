$ErrorActionPreference = "Stop"

$root    = $PSScriptRoot
$layout  = Join-Path $root "layout"
$exe     = Join-Path $root "out\SurrealUWP.exe"
$manifest = Join-Path $root "AppxManifest.xml"

if (-not (Test-Path $exe))      { throw "missing $exe - run build.bat first" }
if (-not (Test-Path $manifest)) { throw "missing $manifest" }

New-Item -ItemType Directory -Force -Path $layout | Out-Null

Copy-Item $exe (Join-Path $layout "SurrealUWP.exe") -Force
Copy-Item $manifest (Join-Path $layout "AppxManifest.xml") -Force

# Widget resources (fonts, styles) are loaded from SurrealEngine.pk3 beside the exe.
$pk3 = Join-Path (Join-Path $root '..') 'build\Release\SurrealEngine.pk3'
if (Test-Path $pk3) { Copy-Item $pk3 (Join-Path $layout "SurrealEngine.pk3") -Force }
else { throw "missing $pk3 - build the desktop target first" }

& (Join-Path $root "make-assets.ps1") | Out-Null

Write-Output "layout assembled:"
Get-ChildItem -Recurse $layout | Select-Object -ExpandProperty FullName
