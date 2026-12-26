# update.ps1 - safely updates Dia Tune-ups for both release-zip and git-clone installs.
# Never force-kills Dia; locked DLL/EXE files are moved aside to *.old.<timestamp>
# so the updated binaries load on the next Dia restart.

[CmdletBinding()]
param(
    [string]$InstallRoot = (Split-Path -Parent $PSScriptRoot),
    [string]$Repo = 'jinanshm/DiaTune-ups'
)

$ErrorActionPreference = 'Stop'

if (-not $env:LOCALAPPDATA) {
    $env:LOCALAPPDATA = [Environment]::GetFolderPath('LocalApplicationData')
}
$stateDir = Join-Path $env:LOCALAPPDATA 'DiaTweaks'
New-Item -ItemType Directory -Force -Path $stateDir | Out-Null
$logPath = Join-Path $stateDir 'update.log'
$statusPath = Join-Path $stateDir 'update.status.txt'

function Write-Log {
    param([string]$Message)
    $line = "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') $Message"
    Add-Content -LiteralPath $logPath -Value $line -Encoding UTF8 -ErrorAction SilentlyContinue
}

function Set-Status {
    param([string]$Message)
    Write-Log $Message
    Set-Content -LiteralPath $statusPath -Value $Message -Encoding UTF8 -ErrorAction SilentlyContinue
    Write-Host $Message
}

function Replace-FileSafely {
    param(
        [string]$Source,
        [string]$Destination,
        [string]$Stamp
    )
    $destDir = Split-Path -Parent $Destination
    if (-not (Test-Path -LiteralPath $destDir)) {
        New-Item -ItemType Directory -Force -Path $destDir | Out-Null
    }
    try {
        Copy-Item -LiteralPath $Source -Destination $Destination -Force -ErrorAction Stop
    } catch {
        if (Test-Path -LiteralPath $Destination) {
            $bak = "$Destination.old.$Stamp"
            Move-Item -LiteralPath $Destination -Destination $bak -Force -ErrorAction Stop
            Copy-Item -LiteralPath $Source -Destination $Destination -Force -ErrorAction Stop
            Write-Log "Replaced locked file via backup: $bak"
        } else {
            throw
        }
    }
}

try {
    $InstallRoot = [System.IO.Path]::GetFullPath($InstallRoot)
    if (-not (Test-Path -LiteralPath $InstallRoot)) {
        throw "Install folder not found: $InstallRoot"
    }

    # Clear log header for this update run
    Set-Content -LiteralPath $logPath -Value "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') Starting update in $InstallRoot" -Encoding UTF8
    $stamp = Get-Date -Format 'yyyyMMddHHmmss'

    # Clean up old unlocked backup binaries from previous updates
    $binDir = Join-Path $InstallRoot 'bin'
    if (Test-Path -LiteralPath $binDir) {
        Get-ChildItem -LiteralPath $binDir -Filter '*.old.*' -File -ErrorAction SilentlyContinue | ForEach-Object {
            Remove-Item -LiteralPath $_.FullName -Force -ErrorAction SilentlyContinue
        }
    }

    $gitDir = Join-Path $InstallRoot '.git'
    if (Test-Path -LiteralPath $gitDir) {
        Write-Log "Detected git clone install."
        $git = Get-Command git -ErrorAction SilentlyContinue
        if (-not $git) {
            throw "git is not installed on PATH."
        }
        Push-Location -LiteralPath $InstallRoot
        try {
            $prevEap = $ErrorActionPreference
            $ErrorActionPreference = 'Continue'
            try {
                $beforeSha = (& git rev-parse HEAD 2>$null | Out-String).Trim()
                $pullLines = & git pull --ff-only origin master 2>&1
                $pullCode = $LASTEXITCODE
            } finally {
                $ErrorActionPreference = $prevEap
            }
            $pullOut = ($pullLines | ForEach-Object { "$_" }) -join "`n"
            Write-Log "git pull (exit=$pullCode): $pullOut"
            if ($pullCode -ne 0) {
                throw "git pull failed (exit $pullCode): $pullOut"
            }
            $afterSha = (& git rev-parse HEAD 2>$null | Out-String).Trim()
            $short = if ($afterSha.Length -ge 7) { $afterSha.Substring(0, 7) } else { $afterSha }
            Write-Log "HEAD: $beforeSha -> $afterSha"

            $buildScript = Join-Path $InstallRoot 'scripts\build.ps1'
            if (Test-Path -LiteralPath $buildScript) {
                $prevEap = $ErrorActionPreference
                $ErrorActionPreference = 'Continue'
                try {
                    $buildLines = & powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File $buildScript -SkipAgent -NoKillDia 2>&1
                    $buildCode = $LASTEXITCODE
                } finally {
                    $ErrorActionPreference = $prevEap
                }
                $buildOut = ($buildLines | ForEach-Object { "$_" }) -join "`n"
                Write-Log "build (exit=$buildCode): $buildOut"
                if ($buildCode -ne 0) {
                    throw "Build failed (exit $buildCode). Check $logPath."
                }
            }

            if ($beforeSha -and $beforeSha -eq $afterSha) {
                Set-Status "Already up to date ($short). Rebuilt current version."
            } else {
                Set-Status "Updated to $short. Restart Dia to load the new build."
            }
        } finally {
            Pop-Location
        }
        exit 0
    }

    # Release-zip install path (no .git, no compiler needed)
    Write-Log "Detected release-zip install; querying GitHub Releases for $Repo."
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $headers = @{
        'User-Agent' = 'DiaTweaks-Updater/1.2'
        'Accept'     = 'application/vnd.github+json'
    }
    $release = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases/latest" -Headers $headers -TimeoutSec 20
    $tag = [string]$release.tag_name
    if (-not $tag) {
        throw "Could not determine latest release tag from GitHub."
    }

    $asset = $release.assets | Where-Object { $_.name -like 'DiaTuneups-Windows-*.zip' } | Select-Object -First 1
    if (-not $asset -or -not $asset.browser_download_url) {
        throw "Release $tag does not contain a DiaTuneups-Windows-*.zip asset."
    }

    $tmpDir = Join-Path $env:TEMP ("diatweaks-update-" + $stamp)
    $zipPath = Join-Path $tmpDir $asset.name
    $extractDir = Join-Path $tmpDir 'extract'
    New-Item -ItemType Directory -Force -Path $extractDir | Out-Null

    try {
        Write-Log "Downloading $($asset.browser_download_url)..."
        Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zipPath -Headers @{ 'User-Agent' = 'DiaTweaks-Updater/1.2' } -UseBasicParsing -TimeoutSec 60
        Expand-Archive -LiteralPath $zipPath -DestinationPath $extractDir -Force

        # Handle zip with or without single top-level folder
        $sourceRoot = $extractDir
        $topItems = @(Get-ChildItem -LiteralPath $extractDir)
        if ($topItems.Count -eq 1 -and $topItems[0].PSIsContainer -and -not (Test-Path -LiteralPath (Join-Path $extractDir 'diatweaks.cmd'))) {
            $sourceRoot = $topItems[0].FullName
        }

        $files = @(Get-ChildItem -LiteralPath $sourceRoot -Recurse -File)
        if ($files.Count -eq 0) {
            throw "Downloaded release archive was empty."
        }
        foreach ($f in $files) {
            $rel = $f.FullName.Substring($sourceRoot.Length).TrimStart('\', '/')
            $dest = Join-Path $InstallRoot $rel
            Replace-FileSafely -Source $f.FullName -Destination $dest -Stamp $stamp
        }

        $newChangelog = Join-Path $InstallRoot 'changelog.json'
        if (Test-Path -LiteralPath $newChangelog) {
            Copy-Item -LiteralPath $newChangelog -Destination (Join-Path $stateDir 'changelog.json') -Force -ErrorAction SilentlyContinue
        }

        Set-Status "Updated to $tag. Restart Dia to load the new build."
    } finally {
        Remove-Item -LiteralPath $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
    }
    exit 0
} catch {
    $msg = $_.Exception.Message -replace '\r?\n', ' '
    if ($msg.Length -gt 220) { $msg = $msg.Substring(0, 220) + '...' }
    Set-Status "Update failed: $msg"
    exit 1
}
