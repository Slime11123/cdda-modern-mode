param([Parameter(Mandatory = $true)][string]$RuntimeDir)
$ErrorActionPreference = 'Stop'
$pendingExe = Join-Path $RuntimeDir 'cataclysm-tiles-models-pending.exe'
$pendingInfo = Join-Path $RuntimeDir '.models-pending-build.json'
if (!(Test-Path -LiteralPath $pendingExe)) { exit 0 }
$targetExe = Join-Path $RuntimeDir 'cataclysm-tiles-models-latest.exe'
if (Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq $targetExe }) {
    throw 'Close the running game before applying the prepared update.'
}
$info = Get-Content -LiteralPath $pendingInfo -Raw | ConvertFrom-Json
$expected = $info.DeployedSHA256
if ((Get-FileHash -LiteralPath $pendingExe -Algorithm SHA256).Hash -ne $expected) {
    throw 'Prepared update hash mismatch.'
}
Copy-Item -LiteralPath $pendingExe -Destination $targetExe -Force
if ((Get-FileHash -LiteralPath $targetExe -Algorithm SHA256).Hash -ne $expected) {
    throw 'Installed update hash mismatch.'
}
Copy-Item -LiteralPath $pendingInfo -Destination (Join-Path $RuntimeDir '.models-latest-build.json') -Force
Remove-Item -LiteralPath $pendingExe, $pendingInfo
Write-Output 'Prepared lighting update installed.'
