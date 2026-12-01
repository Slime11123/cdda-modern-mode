param(
    [Parameter(Mandatory = $true)][string]$SourceWorld,
    [Parameter(Mandatory = $true)][string]$Evidence,
    [string]$Tileset = 'UNDEAD_PEOPLE_BASE',
    [string]$Shaderpack = 'off',
    [string]$Executable,
    [switch]$Interior,
    [switch]$Repair,
    [switch]$Pickup,
    [switch]$Bikes,
    [switch]$Carts,
    [switch]$Cabins
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$workspace = (Resolve-Path -LiteralPath (Join-Path $repo '..')).Path
$runtime = Join-Path $workspace 'runtime/p6-sdl3'
$base = Join-Path $workspace 'runtime/0i1'
$source = (Resolve-Path -LiteralPath $SourceWorld).Path
$config = Join-Path $runtime 'user/config'
$evidencePath = [IO.Path]::GetFullPath($Evidence)
if (Test-Path -LiteralPath $evidencePath) {
    throw "Choose a new evidence directory: $evidencePath"
}
New-Item -ItemType Directory -Path $evidencePath | Out-Null
$scratch = Join-Path $evidencePath ('fixture-' + [guid]::NewGuid().ToString('N'))
$user = Join-Path $scratch 'user'
$save = Join-Path $user 'save'
$packDir = Join-Path $scratch 'shaderpacks'
$exe = Join-Path $scratch 'cataclysm-tiles.exe'
$process = $null
$environment = @('Path', 'CDDA_FP3D', 'CDDA_FP3D_START_ACTIVE', 'CDDA_FP3D_VEHICLE_QA',
                 'CDDA_FP3D_VEHICLE_QA_INTERIOR', 'CDDA_FP3D_VEHICLE_QA_REPAIR',
                 'CDDA_FP3D_VEHICLE_QA_PICKUP', 'CDDA_FP3D_VEHICLE_QA_BIKES',
                 'CDDA_FP3D_VEHICLE_QA_CARTS', 'CDDA_FP3D_VEHICLE_QA_CABINS',
                 'CATA_IRIS_COMPILER', 'CATA_IRIS_DXC',
                 'CATA_IRIS_PYTHON')
$previous = @{}
foreach ($key in $environment) {
    $previous[$key] = [Environment]::GetEnvironmentVariable($key, 'Process')
}
try {
    New-Item -ItemType Directory -Path $save, $packDir, (Join-Path $user 'gfx') | Out-Null
    Copy-Item -LiteralPath $source -Destination (Join-Path $save 'Vehicle_Render_QA') -Recurse
    New-Item -ItemType Directory -Path (Join-Path $user 'config') | Out-Null
    foreach ($name in @('options.json', 'fonts.json', 'keybindings.json')) {
        Copy-Item -LiteralPath (Join-Path $config $name) -Destination (Join-Path $user 'config')
    }
    $optionsFile = Join-Path $user 'config/options.json'
    $options = Get-Content -LiteralPath $optionsFile -Raw -Encoding UTF8 | ConvertFrom-Json
    ($options | Where-Object name -eq 'TILES').value = $Tileset
    ($options | Where-Object name -eq 'FP3D_VIEW').value = '3d'
    ($options | Where-Object name -eq 'FULLSCREEN').value = 'no'
    $options | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $optionsFile -Encoding utf8NoBOM
    if ($Tileset -eq 'UNDEAD_PEOPLE_BASE') {
        $tiles = Join-Path $runtime 'user/gfx/MSX++UnDeadPeopleEdition'
        New-Item -ItemType Junction -Path (Join-Path $user 'gfx/UndeadPeople') -Target $tiles | Out-Null
    }
    $buildExe = if ($Executable) { (Resolve-Path -LiteralPath $Executable).Path } else {
        Join-Path $workspace 'build/p6-sdl3/src/cataclysm-tiles.exe'
    }
    Copy-Item -LiteralPath $buildExe -Destination $exe
    Set-Content -LiteralPath (Join-Path $packDir '.selected') -Value $Shaderpack -Encoding ascii
    $env:Path = "$runtime;$(Join-Path $workspace '.tools/ucrt64/bin');$env:Path"
    if ($Shaderpack -ne 'off') {
        Copy-Item -LiteralPath (Join-Path $runtime "shaderpacks/$Shaderpack") -Destination $packDir
        $env:CATA_IRIS_COMPILER = Join-Path $repo 'tools/compile-iris-d3d12.py'
        $env:CATA_IRIS_PYTHON = (Get-Command python.exe).Source
        $kit = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10/bin'
        $dxc = Get-ChildItem -LiteralPath $kit -Filter dxc.exe -Recurse |
            Where-Object { $_.Directory.Name -eq 'x64' } | Sort-Object FullName -Descending |
            Select-Object -First 1
        if ($dxc) {
            $env:CATA_IRIS_DXC = $dxc.FullName
        }
    }
    $env:CDDA_FP3D = '1'
    $env:CDDA_FP3D_START_ACTIVE = '1'
    $env:CDDA_FP3D_VEHICLE_QA = $evidencePath
    $env:CDDA_FP3D_VEHICLE_QA_INTERIOR = if ($Interior) { '1' } else { $null }
    $env:CDDA_FP3D_VEHICLE_QA_REPAIR = if ($Repair) { '1' } else { $null }
    $env:CDDA_FP3D_VEHICLE_QA_PICKUP = if ($Pickup) { '1' } else { $null }
    $env:CDDA_FP3D_VEHICLE_QA_BIKES = if ($Bikes) { '1' } else { $null }
    $env:CDDA_FP3D_VEHICLE_QA_CARTS = if ($Carts) { '1' } else { $null }
    $env:CDDA_FP3D_VEHICLE_QA_CABINS = if ($Cabins) { '1' } else { $null }
    $launch = @{
        FilePath = $exe
        ArgumentList = '--basepath "{0}/" --userdir "{1}/" --world Vehicle_Render_QA' -f $base, $user
        WorkingDirectory = $scratch
        WindowStyle = 'Hidden'
        PassThru = $true
        RedirectStandardOutput = Join-Path $evidencePath 'stdout.log'
        RedirectStandardError = Join-Path $evidencePath 'stderr.log'
    }
    $process = Start-Process @launch
    $last = if ($Interior) { 0 } elseif ($Cabins) { 11 } elseif ($Carts) { 21 } elseif ($Bikes) { 11 } else { 4 }
    $deadline = [DateTime]::UtcNow.AddMinutes(3)
    $lastImage = Join-Path $evidencePath "vehicle-$last.bmp"
    while ([DateTime]::UtcNow -lt $deadline -and !$process.HasExited) {
        if (Test-Path -LiteralPath $lastImage) {
            Start-Sleep -Milliseconds 600
            return
        }
        Start-Sleep -Milliseconds 250
    }
    if ($process.HasExited) {
        throw "Vehicle fixture exited with code $($process.ExitCode). See $evidencePath"
    }
    throw "Vehicle fixture timed out. See $evidencePath"
} finally {
    if ($process -and !$process.HasExited) {
        Stop-Process -Id $process.Id
        $process.WaitForExit()
    }
    $debugLog = Join-Path $user 'config/debug.log'
    if (Test-Path -LiteralPath $debugLog) {
        Copy-Item -LiteralPath $debugLog -Destination (Join-Path $evidencePath 'debug.log')
    }
    foreach ($key in $environment) {
        [Environment]::SetEnvironmentVariable($key, $previous[$key], 'Process')
    }
    if (Test-Path -LiteralPath $scratch) {
        $root = (Resolve-Path -LiteralPath $scratch).Path
        if ([IO.Path]::GetDirectoryName($root) -ne $evidencePath) {
            throw "Unexpected fixture path: $root"
        }
        $junction = Join-Path $user 'gfx/UndeadPeople'
        if (Test-Path -LiteralPath $junction) {
            Remove-Item -LiteralPath $junction -Force
        }
        Remove-Item -LiteralPath $root -Recurse -Force
    }
}
