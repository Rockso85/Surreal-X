# Packs the UWP layout into a signed MSIX for Xbox Dev Mode deployment.
#
# Creates a self-signed code-signing certificate (CN=SurrealUWPDev) if one is not already in the
# current user's store, exports the .cer next to the package (the console has to trust it), then
# packs and signs.
$ErrorActionPreference = "Stop"

$root    = $PSScriptRoot
$layout  = Join-Path $root "layout"
$outDir  = Join-Path $root "msix"
$msix    = Join-Path $outDir "SurrealX.msix"
$cer     = Join-Path $outDir "SurrealUWPDev.cer"
$pfx     = Join-Path $outDir "SurrealUWPDev.pfx"
$subject = "CN=SurrealUWPDev"
$pfxPass = ConvertTo-SecureString -String "surrealdev" -Force -AsPlainText

# The .pfx is a local development key: it is recreated here when missing and never committed.
$sdkRoot = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin"
$sdkBin = Get-ChildItem -Path $sdkRoot -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName "x64\makeappx.exe") } |
    Sort-Object Name -Descending |
    Select-Object -First 1 |
    ForEach-Object { Join-Path $_.FullName "x64" }
if (-not $sdkBin) { throw "no Windows SDK with makeappx.exe found under $sdkRoot" }
$makeappx = Join-Path $sdkBin "makeappx.exe"
$signtool = Join-Path $sdkBin "signtool.exe"
foreach ($tool in @($makeappx, $signtool)) {
    if (-not (Test-Path $tool)) { throw "missing $tool" }
}
if (-not (Test-Path (Join-Path $layout "AppxManifest.xml"))) { throw "missing layout - run make-layout.ps1" }

New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $subject } | Select-Object -First 1
if (-not $cert) {
    Write-Output "[msix] creating self-signed code signing certificate $subject"
    $cert = New-SelfSignedCertificate `
        -Type Custom `
        -Subject $subject `
        -KeyUsage DigitalSignature `
        -FriendlyName "SurrealUWP dev signing" `
        -CertStoreLocation "Cert:\CurrentUser\My" `
        -TextExtension @("2.5.29.37={text}1.3.6.1.5.5.7.3.3", "2.5.29.19={text}")
}
Write-Output "[msix] certificate: $($cert.Thumbprint)"

Export-Certificate -Cert $cert -FilePath $cer -Force | Out-Null
Export-PfxCertificate -Cert $cert -FilePath $pfx -Password $pfxPass -Force | Out-Null

if (Test-Path $msix) { Remove-Item $msix -Force }
& $makeappx pack /d $layout /p $msix /o | Out-Null
if ($LASTEXITCODE -ne 0) { throw "makeappx failed ($LASTEXITCODE)" }

& $signtool sign /fd SHA256 /f $pfx /p "surrealdev" $msix | Out-Null
if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE)" }

& $signtool verify /pa $msix | Out-Null
Write-Output "[msix] verify exit=$LASTEXITCODE"

Write-Output "[msix] package : $msix"
Write-Output "[msix] cert    : $cer"
Get-Item $msix | Select-Object Name, Length
