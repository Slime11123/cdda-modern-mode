$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$gameRoot = $PSScriptRoot
$tilesetFolder = 'MSX++UnDeadPeopleEdition'
$tilesetCommit = '837566f5459e7a7d64ec1688a3cd429bfbb21dbf'
$tilesetArchiveFolder = "UndeadPeopleTileset-$tilesetCommit/TILESETS/gfx/$tilesetFolder/"

if (!(Test-Path -LiteralPath (Join-Path $gameRoot 'cataclysm-tiles.exe') -PathType Leaf) -or
    !(Test-Path -LiteralPath (Join-Path $gameRoot 'data') -PathType Container) -or
    !(Test-Path -LiteralPath (Join-Path $gameRoot 'gfx') -PathType Container)) {
    Write-Host '请先完整解压游戏，并把两个安装脚本放在 cataclysm-tiles.exe 同一目录。' -ForegroundColor Red
    exit 1
}

$packs = @(
    @{
        Name = 'Photon v1.4'
        Uri = 'https://cdn.modrinth.com/data/lLqFfGNs/versions/BnGklH5y/photon_v1.4.zip'
        Sha256 = 'DA0929B38F5FD99BEFAAA8CD141CBF60E1FAD05B92D916D0EEEEE7C79F86C0FD'
        Directory = (Join-Path $gameRoot 'shaderpacks')
        FileName = 'photon_v1.4.zip'
    }
    @{
        Name = 'UndeadPeople'
        Uri = "https://codeload.github.com/Xenikos/UndeadPeopleTileset/zip/$tilesetCommit"
        Sha256 = '4D5F0C7412A23B22C568660C33734E2A2F948D918F26A4C06018A390272C52EC'
        Directory = (Join-Path $gameRoot 'user/gfx')
        FileName = $tilesetFolder
        ArchiveFolder = $tilesetArchiveFolder
    }
)

function Test-Tileset([string] $Path) {
    (Test-Path -LiteralPath (Join-Path $Path 'tileset.txt') -PathType Leaf) -and
    (Test-Path -LiteralPath (Join-Path $Path 'tile_config.json') -PathType Leaf)
}

function Get-Sha256([string] $Path) {
    $stream = [IO.File]::OpenRead($Path)
    try {
        $sha256 = [Security.Cryptography.SHA256]::Create()
        try {
            [BitConverter]::ToString($sha256.ComputeHash($stream)).Replace('-', '')
        } finally {
            $sha256.Dispose()
        }
    } finally {
        $stream.Dispose()
    }
}

function Install-Pack($Pack) {
    $destination = Join-Path $Pack.Directory $Pack.FileName
    if ($Pack.ArchiveFolder -and (Test-Tileset (Join-Path $gameRoot "gfx/$tilesetFolder"))) {
        Write-Host 'UndeadPeople 已安装在游戏的 gfx 目录。'
        return
    }
    if (Test-Path -LiteralPath $destination) {
        if ($Pack.ArchiveFolder) {
            $installed = Test-Tileset $destination
        } else {
            $installed = (Test-Path -LiteralPath $destination -PathType Leaf) -and
                (Get-Sha256 $destination) -eq $Pack.Sha256
        }
        if (!$installed) {
            throw "目标已存在且与安装包不符，请检查 $destination"
        }
        Write-Host "$($Pack.Name) 已安装。"
        return
    }

    # Stage on the destination volume so the final operation can rename into place.
    $staging = Join-Path $Pack.Directory ('.asset-install-' + [guid]::NewGuid().ToString('N'))
    [IO.Directory]::CreateDirectory($staging) | Out-Null
    $archive = Join-Path $staging 'download.zip'
    $extracted = Join-Path $staging 'tileset'
    try {
        Write-Host "正在下载 $($Pack.Name) ..."
        & "$env:SystemRoot\System32\curl.exe" --fail --silent --show-error --location `
            --proto '=https' --proto-redir '=https' --connect-timeout 15 --max-time 600 --retry 2 --retry-delay 3 `
            --output $archive $Pack.Uri
        if ($LASTEXITCODE -ne 0) {
            throw "下载失败，curl 退出码 $LASTEXITCODE。"
        }
        if ((Get-Sha256 $archive) -ne $Pack.Sha256) {
            throw '下载文件的 SHA-256 与预期不符。'
        }

        if ($Pack.ArchiveFolder) {
            [IO.Directory]::CreateDirectory($extracted) | Out-Null
            $zip = [IO.Compression.ZipFile]::OpenRead($archive)
            try {
                foreach ($entry in $zip.Entries) {
                    if (!$entry.FullName.StartsWith($Pack.ArchiveFolder, [StringComparison]::Ordinal) -or !$entry.Name) {
                        continue
                    }
                    $name = $entry.FullName.Substring($Pack.ArchiveFolder.Length)
                    if ($name -notmatch '^[A-Za-z0-9][A-Za-z0-9_.+-]*\.(png|json|txt|md)$') {
                        throw "图块目录包含意外文件：$name"
                    }
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $extracted $name))
                }
            } finally {
                $zip.Dispose()
            }
            if (!(Test-Tileset $extracted)) {
                throw '图块包缺少 tileset.txt 或 tile_config.json。'
            }
            [IO.Directory]::Move($extracted, $destination)
        } else {
            [IO.File]::Move($archive, $destination)
        }
        Write-Host "已安装 $($Pack.Name)。"
    } finally {
        if ([IO.Directory]::Exists($extracted)) {
            foreach ($file in [IO.Directory]::EnumerateFiles($extracted)) {
                [IO.File]::Delete($file)
            }
            [IO.Directory]::Delete($extracted)
        }
        [IO.File]::Delete($archive)
        [IO.Directory]::Delete($staging)
    }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
Write-Host 'CDDA Modern Mode 可选资源安装'
Write-Host "游戏目录：$gameRoot"
Write-Host '下载来源：Photon 作者的 Modrinth 发布页、UndeadPeople 维护者的 GitHub 仓库。'
Write-Host ''

$failed = $false
foreach ($pack in $packs) {
    try {
        Install-Pack $pack
    } catch {
        $failed = $true
        Write-Host "$($pack.Name) 安装失败：$($_.Exception.Message)" -ForegroundColor Red
    }
}

if ($failed) {
    Write-Host '处理上述错误后，可重新运行安装脚本。'
    exit 1
}

Write-Host '安装完成。进入游戏后，在 F5 光影设置中选择 Photon，在图形选项中选择 UNDEAD_PEOPLE (NEW VERSION)。'
