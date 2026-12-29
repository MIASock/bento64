# Downloads covers for the SNES, NES, Game Boy and Sega games on the SD card from the libretro-thumbnails collection.
# Covers that are already there are kept, so it can be run again after adding games.
param([string]$Card = 'G:')

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = 'Tls12'
Add-Type -AssemblyName System.Drawing

$listUrl = 'https://api.github.com/repos/libretro-thumbnails/{0}/git/trees/master:Named_Boxarts'
$coversUrl = 'https://raw.githubusercontent.com/libretro-thumbnails/{0}/master/Named_Boxarts/'
$systems = @(
    @{ Folder = 'snes'; Files = '.sfc', '.smc'; Repo = 'Nintendo_-_Super_Nintendo_Entertainment_System' }
    @{ Folder = 'nes'; Files = @('.nes'); Repo = 'Nintendo_-_Nintendo_Entertainment_System' }
    @{ Folder = 'gb'; Files = @('.gb'); Repo = 'Nintendo_-_Game_Boy' }
    @{ Folder = 'gbc'; Files = @('.gbc'); Repo = 'Nintendo_-_Game_Boy_Color' }
    @{ Folder = 'sms'; Files = @('.sms'); Repo = 'Sega_-_Master_System_-_Mark_III' }
    @{ Folder = 'gg'; Files = @('.gg'); Repo = 'Sega_-_Game_Gear' }
    @{ Folder = 'sg'; Files = @('.sg'); Repo = 'Sega_-_SG-1000' }
)
$maxSize = 320 # The menu shows them smaller than this, and can't open files over 512 KB

$regions = @(
    '\([^)]*\b(USA|World|U|JU|UE|JUE|W)\b'
    '\([^)]*\b(Europe|Germany|France|Spain|Italy|Netherlands|Sweden|Scandinavia|Australia|UK|World|E|UE|JUE|W)\b'
    '\([^)]*\b(Japan|World|J|JU|JUE|W)\b'
)

function Get-Title ($name) {
    ($name -replace '\s*[(\[].*' -replace '\b(the|and)\b' -replace '[^\p{L}\p{N}]').ToLower()
}

function Test-SameRegion ($a, $b) {
    [bool]($regions | Where-Object { $a -cmatch $_ -and $b -cmatch $_ })
}

function Find-Cover ($game) {
    $exact = $covers[($game -replace '[&`]', '_') + '.png']
    if ($exact) {
        return $exact
    }
    # The shortest name is the normal release, the others have additions like "(Beta)"
    $versions[(Get-Title $game)] |
        Sort-Object { -not (Test-SameRegion $game $_.path) }, { $_.path.Length } |
        Select-Object -First 1
}

function Save-Cover ($cover, $target) {
    # The same picture is only stored once, the other names are links with the name of that file
    while ($cover.mode -eq '120000') {
        $cover = $covers[$web.DownloadString($coverUrl + [uri]::EscapeDataString($cover.path))]
    }
    $bytes = $web.DownloadData($coverUrl + [uri]::EscapeDataString($cover.path))
    $image = [Drawing.Image]::FromStream([IO.MemoryStream]::new($bytes))
    $scale = [Math]::Min(1.0, $maxSize / [Math]::Max($image.Width, $image.Height))
    $small = [Drawing.Bitmap]::new([int]($image.Width * $scale), [int]($image.Height * $scale))
    $graphics = [Drawing.Graphics]::FromImage($small)
    $graphics.InterpolationMode = 'HighQualityBicubic'
    $graphics.PixelOffsetMode = 'HighQuality'
    $graphics.DrawImage($image, 0, 0, $small.Width, $small.Height)
    $small.Save($target, [Drawing.Imaging.ImageFormat]::Png)
    $graphics.Dispose()
    $small.Dispose()
    $image.Dispose()
}

if (-not (Test-Path -LiteralPath "$Card\menu")) {
    throw "There is no menu folder on $Card. Is this the SD card? Another drive can be chosen with -Card E:"
}

Write-Host "Looking for games on $Card"
$files = @(Get-ChildItem -LiteralPath "$Card\" -Recurse -File | Where-Object Extension -in $systems.Files)

$web = [Net.WebClient]::new()
$web.Encoding = [Text.Encoding]::UTF8
$new = 0
$kept = 0
$missing = @()
$failed = @()

foreach ($system in $systems) {
    $games = @($files | Where-Object Extension -in $system.Files | Sort-Object BaseName -Unique | ForEach-Object BaseName)
    if (-not $games) {
        continue
    }

    $coverUrl = $coversUrl -f $system.Repo
    $covers = @{}
    $versions = @{}
    foreach ($cover in (Invoke-RestMethod ($listUrl -f $system.Repo) -UserAgent 'get-covers').tree) {
        $covers[$cover.path] = $cover
        $versions[(Get-Title $cover.path)] += @($cover)
    }
    $folder = "$Card\menu\metadata\$($system.Folder)"
    [void](New-Item -ItemType Directory -Force $folder)

    for ($i = 0; $i -lt $games.Count; $i++) {
        $game = $games[$i]
        $target = "$folder\$game.png"
        if (Test-Path -LiteralPath $target) {
            $kept++
            continue
        }
        $cover = Find-Cover $game
        if (-not $cover) {
            $missing += "$($system.Folder): $game"
            continue
        }
        Write-Host "$($system.Folder) $($i + 1)/$($games.Count) $game"
        try {
            Save-Cover $cover $target
            $new++
        } catch {
            $failed += "$($system.Folder): $game ($($_.Exception.Message))"
        }
    }
}

Write-Host "`n$new new covers, $kept already there, $($missing.Count) not in the collection, $($failed.Count) failed"
if ($missing) {
    Write-Host "`nNot in the collection:`n  $($missing -join "`n  ")"
}
if ($failed) {
    Write-Host "`nFailed, run this again to retry:`n  $($failed -join "`n  ")"
}
