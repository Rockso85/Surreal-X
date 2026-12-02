param(
    [string]$Pfn = "Rockso85.SurrealX_9k9pntrdg00cg",
    [string]$AppId = "App"
)

$uri = "shell:appsFolder\$Pfn!$AppId"
Write-Output "launching $uri"

# explorer.exe is the reliable path for activating a registered packaged app.
Start-Process -FilePath "explorer.exe" -ArgumentList $uri

Start-Sleep -Seconds 3

$p = Get-Process -Name "SurrealUWP" -ErrorAction SilentlyContinue
if ($p) {
    Write-Output ("process started: pid={0} title='{1}'" -f $p.Id, $p.MainWindowTitle)
} else {
    Write-Output "process not visible yet"
}
