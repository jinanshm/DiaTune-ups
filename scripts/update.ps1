# update.ps1 - safely updates Dia Tune-ups for both release-zip and git-clone installs.
# Never force-kills Dia. Binaries are staged and swapped atomically; locked DLL/EXE
# files are moved aside to *.old.<timestamp> so updated binaries load on the next restart.
# On any copy/swap failure during a release-zip install, all modified files are rolled back.

[CmdletBinding()]
param(
    [string]$InstallRoot = (Split-Path -Parent $PSScriptRoot),
    [string]$Repo = 'jinanshm/DiaTune-ups',
    [string]$Branch = 'master',
    [ValidateSet('auto', 'git', 'release')]
    [string]$Mode = 'auto',
    [string]$TargetTag = '',
    [string]$ZipPath = '',
    [string]$ExpectedSha256 = '',
    [string]$StateDir = '',
    [switch]$CheckOnly,
    [switch]$Force,
    [switch]$NoRestartWatcher
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

# Normalize paths (defensive against trailing backslashes or stray quotes from CreateProcessW)
$InstallRoot = $InstallRoot.Trim().Trim('"').TrimEnd('\', '/')
if ($InstallRoot -match '^[A-Za-z]:$') { $InstallRoot += '\' }

if (-not $StateDir) {
    if (-not $env:LOCALAPPDATA) {
        $env:LOCALAPPDATA = [Environment]::GetFolderPath('LocalApplicationData')
    }
    $StateDir = Join-Path $env:LOCALAPPDATA 'DiaTweaks'
} else {
    $StateDir = $StateDir.Trim().Trim('"').TrimEnd('\', '/')
}
New-Item -ItemType Directory -Force -Path $StateDir | Out-Null
$logPath = Join-Path $StateDir 'update.log'
$statusPath = Join-Path $StateDir 'update.status.txt'
$utf8NoBom = [System.Text.UTF8Encoding]::new($false)

function Write-Log {
    param([string]$Message)
    $line = "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') $Message"
    try {
        [System.IO.File]::AppendAllText($logPath, $line + "`r`n", $utf8NoBom)
    } catch {}
}

function Set-Status {
    param([string]$Message)
    $singleLine = ($Message -replace '[\r\n]+', ' ').Trim()
    Write-Log $singleLine
    try {
        $tmp = "$statusPath.tmp.$PID"
        [System.IO.File]::WriteAllText($tmp, $singleLine, $utf8NoBom)
        Move-Item -LiteralPath $tmp -Destination $statusPath -Force -ErrorAction Stop
    } catch {
        try { [System.IO.File]::WriteAllText($statusPath, $singleLine, $utf8NoBom) } catch {}
    }
    Write-Host $singleLine
}

function Enable-ModernTls {
    try {
        $proto = [Net.SecurityProtocolType]::Tls12
        try {
            $proto = $proto -bor [Net.SecurityProtocolType]::Tls13
        } catch {}
        [Net.ServicePointManager]::SecurityProtocol = $proto
    } catch {}
}

function Get-GitHubHeaders {
    param([switch]$Api)
    $h = @{ 'User-Agent' = 'DiaTweaks-Updater/1.3' }
    if ($Api) {
        $h['Accept'] = 'application/vnd.github+json'
        $h['X-GitHub-Api-Version'] = '2022-11-28'
    }
    $token = if ($env:GITHUB_TOKEN) { $env:GITHUB_TOKEN } elseif ($env:GH_TOKEN) { $env:GH_TOKEN } else { '' }
    if ($token -and $Api) {
        $h['Authorization'] = "Bearer $token"
    }
    return $h
}

function Get-FileSha256Hex {
    param([string]$Path)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $fs = [System.IO.File]::OpenRead($Path)
        try {
            $hash = $sha.ComputeHash($fs)
            return ([System.BitConverter]::ToString($hash) -replace '-', '').ToLowerInvariant()
        } finally {
            $fs.Dispose()
        }
    } finally {
        $sha.Dispose()
    }
}

function Test-PeHeader {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
    $info = Get-Item -LiteralPath $Path
    if ($info.Length -lt 64) { return $false }
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $b0 = $fs.ReadByte()
        $b1 = $fs.ReadByte()
        return ($b0 -eq 0x4D -and $b1 -eq 0x5A) # 'MZ'
    } finally {
        $fs.Dispose()
    }
}

function Get-LocalVersion {
    param([string]$Root)
    $verFile = Join-Path $Root 'VERSION'
    if (Test-Path -LiteralPath $verFile -PathType Leaf) {
        try {
            $v = ([System.IO.File]::ReadAllText($verFile, $utf8NoBom)).Trim()
            if ($v) { return ($v -replace '^[vV]', '') }
        } catch {}
    }
    $clFile = Join-Path $Root 'changelog.json'
    if (Test-Path -LiteralPath $clFile -PathType Leaf) {
        try {
            $raw = [System.IO.File]::ReadAllText($clFile, $utf8NoBom)
            $raw = $raw.TrimStart([char]0xFEFF)
            $json = $raw | ConvertFrom-Json
            if ($json.versions -and $json.versions.Count -gt 0 -and $json.versions[0].version) {
                return (([string]$json.versions[0].version).Trim() -replace '^[vV]', '')
            }
        } catch {}
    }
    return ''
}

function Parse-SemVer {
    param([string]$Version)
    if (-not $Version) { return $null }
    $clean = $Version.Trim() -replace '^[vV]', ''
    $clean = ($clean -split '\+')[0] # strip build metadata
    if ($clean -notmatch '^(\d+)\.(\d+)(?:\.(\d+))?(?:-(.+))?$') { return $null }
    return [pscustomobject]@{
        Major      = [int]$Matches[1]
        Minor      = [int]$Matches[2]
        Patch      = if ($Matches[3]) { [int]$Matches[3] } else { 0 }
        PreRelease = if ($Matches[4]) { $Matches[4] } else { '' }
        Raw        = $clean
    }
}

# Returns -1 if Left < Right, 0 if equal, 1 if Left > Right
function Compare-SemVer {
    param([string]$Left, [string]$Right)
    $a = Parse-SemVer $Left
    $b = Parse-SemVer $Right
    if (-not $a -and -not $b) { return 0 }
    if (-not $a) { return -1 }
    if (-not $b) { return 1 }

    foreach ($field in @('Major', 'Minor', 'Patch')) {
        if ($a.$field -lt $b.$field) { return -1 }
        if ($a.$field -gt $b.$field) { return 1 }
    }

    if (-not $a.PreRelease -and -not $b.PreRelease) { return 0 }
    if (-not $a.PreRelease) { return 1 }  # 1.2.3 > 1.2.3-rc1
    if (-not $b.PreRelease) { return -1 } # 1.2.3-rc1 < 1.2.3

    $pa = $a.PreRelease -split '\.'
    $pb = $b.PreRelease -split '\.'
    $len = [Math]::Max($pa.Count, $pb.Count)
    for ($i = 0; $i -lt $len; $i++) {
        if ($i -ge $pa.Count) { return -1 }
        if ($i -ge $pb.Count) { return 1 }
        $ia = 0; $ib = 0
        $na = [int]::TryParse($pa[$i], [ref]$ia)
        $nb = [int]::TryParse($pb[$i], [ref]$ib)
        if ($na -and $nb) {
            if ($ia -lt $ib) { return -1 }
            if ($ia -gt $ib) { return 1 }
        } elseif ($na -and -not $nb) {
            return -1
        } elseif (-not $na -and $nb) {
            return 1
        } else {
            $cmp = [string]::Compare($pa[$i], $pb[$i], [StringComparison]::OrdinalIgnoreCase)
            if ($cmp -ne 0) { return [Math]::Sign($cmp) }
        }
    }
    return 0
}

function Test-ProtectedUserPath {
    param([string]$RelativePath)
    $norm = ($RelativePath -replace '/', '\').TrimStart('\').ToLowerInvariant()
    if (-not $norm) { return $true }
    $protectedPrefixes = @('local\', 'library\', 'boosts\', '.git\')
    foreach ($p in $protectedPrefixes) {
        if ($norm.StartsWith($p)) { return $true }
    }
    $protectedFiles = @(
        'state.json', 'xaml.cfg', 'local-state.json', 'devmode.ini',
        'update.log', 'update.status.txt', 'agent.log', 'xaml.log',
        'xaml.tree.txt', 'normalLaunch.applied'.ToLowerInvariant(),
        'segoeUiVariable.applied'.ToLowerInvariant()
    )
    if ($protectedFiles -contains $norm) { return $true }
    return $false
}

function Cleanup-OldArtifacts {
    param([string]$Root)
    $dirs = @($Root, (Join-Path $Root 'bin'))
    foreach ($d in $dirs) {
        if (-not (Test-Path -LiteralPath $d)) { continue }
        foreach ($pattern in @('*.old.*', '*.bak.*', '*.new.*', '*.failed.*')) {
            Get-ChildItem -LiteralPath $d -Filter $pattern -File -ErrorAction SilentlyContinue | ForEach-Object {
                Remove-Item -LiteralPath $_.FullName -Force -ErrorAction SilentlyContinue
            }
        }
    }
}

function Clear-ReadOnly {
    param([string]$Path)
    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        try {
            $item = Get-Item -LiteralPath $Path -Force -ErrorAction Stop
            if ($item.Attributes -band [System.IO.FileAttributes]::ReadOnly) {
                $item.Attributes = $item.Attributes -bxor [System.IO.FileAttributes]::ReadOnly
            }
        } catch {}
    }
}

function Test-WatcherRunning {
    param([string]$ExePath)
    $full = [System.IO.Path]::GetFullPath($ExePath)
    $procs = @(Get-Process -Name 'diatweaks-watch' -ErrorAction SilentlyContinue)
    foreach ($p in $procs) {
        try {
            if ($p.Path -and ([System.IO.Path]::GetFullPath($p.Path) -ieq $full)) {
                return $true
            }
        } catch {
            return $true
        }
    }
    return $false
}

function Restart-WatcherIfNeeded {
    param(
        [string]$Root,
        [bool]$WasRunning,
        [bool]$Changed
    )
    if ($NoRestartWatcher -or -not $WasRunning -or -not $Changed) { return }
    $watchExe = Join-Path $Root 'bin\diatweaks-watch.exe'
    if (-not (Test-Path -LiteralPath $watchExe -PathType Leaf)) { return }

    Write-Log "Restarting diatweaks-watch.exe to load updated watcher..."
    try {
        $ev = [System.Threading.EventWaitHandle]::OpenExisting('Local\DiaTweaks.Watch.Stop')
        [void]$ev.Set()
        $ev.Dispose()
    } catch {}

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt 3) {
        if (-not (Get-Process -Name 'diatweaks-watch' -ErrorAction SilentlyContinue)) { break }
        Start-Sleep -Milliseconds 150
    }
    Get-Process -Name 'diatweaks-watch' -ErrorAction SilentlyContinue | ForEach-Object {
        try {
            Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
            [void]$_.WaitForExit(2000)
        } catch {}
    }

    try {
        Start-Process -FilePath $watchExe -ArgumentList '--watch' `
            -WorkingDirectory (Split-Path -Parent $watchExe) `
            -WindowStyle Hidden | Out-Null
        Write-Log "Restarted diatweaks-watch.exe --watch."
    } catch {
        Write-Log "Warning: failed to restart diatweaks-watch.exe: $($_.Exception.Message)"
    }
}

function Sync-StateChangelog {
    param([string]$Root)
    $src = Join-Path $Root 'changelog.json'
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { return }
    $dst = Join-Path $StateDir 'changelog.json'
    $needsCopy = -not (Test-Path -LiteralPath $dst -PathType Leaf)
    if (-not $needsCopy) {
        try {
            $needsCopy = (Get-FileSha256Hex $src) -ne (Get-FileSha256Hex $dst)
        } catch {
            $needsCopy = $true
        }
    }
    if ($needsCopy) {
        Copy-Item -LiteralPath $src -Destination $dst -Force -ErrorAction SilentlyContinue
    }
}

function Expand-ReleaseZipSafe {
    param(
        [string]$ArchivePath,
        [string]$DestinationDir
    )
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $fullDest = [System.IO.Path]::GetFullPath($DestinationDir).TrimEnd('\', '/') + '\'
    $zip = [System.IO.Compression.ZipFile]::OpenRead($ArchivePath)
    try {
        foreach ($entry in $zip.Entries) {
            $rel = ($entry.FullName -replace '/', '\').TrimStart('\')
            if (-not $rel) { continue }
            $outPath = [System.IO.Path]::GetFullPath((Join-Path $fullDest $rel))
            if (-not $outPath.StartsWith($fullDest, [StringComparison]::OrdinalIgnoreCase)) {
                throw "Refusing unsafe zip entry path: $($entry.FullName)"
            }
            if ($entry.FullName.EndsWith('/') -or $entry.FullName.EndsWith('\') -or -not $entry.Name) {
                New-Item -ItemType Directory -Force -Path $outPath | Out-Null
                continue
            }
            $parent = Split-Path -Parent $outPath
            if (-not (Test-Path -LiteralPath $parent)) {
                New-Item -ItemType Directory -Force -Path $parent | Out-Null
            }
            [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $outPath, $true)
        }
    } finally {
        $zip.Dispose()
    }
}

function Resolve-ReleaseMetadata {
    param([string]$RepoName, [string]$TagOverride)
    $headers = Get-GitHubHeaders -Api
    $apiUrl = if ($TagOverride) {
        "https://api.github.com/repos/$RepoName/releases/tags/$TagOverride"
    } else {
        "https://api.github.com/repos/$RepoName/releases/latest"
    }

    try {
        $release = Invoke-RestMethod -Uri $apiUrl -Headers $headers -TimeoutSec 20
        $tag = [string]$release.tag_name
        if (-not $tag) { throw "GitHub API returned no tag_name." }

        $exactName = "DiaTuneups-Windows-$tag.zip"
        $asset = $release.assets | Where-Object { $_.name -ieq $exactName } | Select-Object -First 1
        if (-not $asset) {
            $asset = $release.assets | Where-Object { $_.name -like 'DiaTuneups-Windows-*.zip' } | Select-Object -First 1
        }
        if (-not $asset -or -not $asset.browser_download_url) {
            throw "Release $tag does not contain a DiaTuneups-Windows-*.zip asset."
        }

        $digest = ''
        if ($asset.digest -and ([string]$asset.digest) -match '^sha256:([0-9a-fA-F]{64})$') {
            $digest = $Matches[1].ToLowerInvariant()
        }
        $sumsAsset = $release.assets | Where-Object { $_.name -ieq 'SHA256SUMS.txt' } | Select-Object -First 1

        return [pscustomobject]@{
            Tag         = $tag
            AssetName   = [string]$asset.name
            AssetUrl    = [string]$asset.browser_download_url
            AssetSize   = [int64]$asset.size
            Sha256      = $digest
            SumsUrl     = if ($sumsAsset) { [string]$sumsAsset.browser_download_url } else { '' }
            Source      = 'api'
        }
    } catch {
        $apiErr = $_.Exception.Message
        Write-Log "GitHub API lookup failed ($apiErr); attempting redirect fallback..."
        $tag = $TagOverride
        if (-not $tag) {
            $req = [System.Net.HttpWebRequest]::Create("https://github.com/$RepoName/releases/latest")
            $req.Method = 'HEAD'
            $req.AllowAutoRedirect = $false
            $req.UserAgent = 'DiaTweaks-Updater/1.3'
            $req.Timeout = 15000
            try {
                $resp = $req.GetResponse()
                $resp.Close()
            } catch [System.Net.WebException] {
                if ($_.Exception.Response) {
                    $loc = $_.Exception.Response.Headers['Location']
                    $_.Exception.Response.Close()
                    if ($loc -match '/releases/tag/([^/?#]+)') {
                        $tag = [Uri]::UnescapeDataString($Matches[1])
                    }
                }
            }
            if (-not $tag -and $resp -and $resp.Headers) {
                $loc = $resp.Headers['Location']
                if ($loc -match '/releases/tag/([^/?#]+)') {
                    $tag = [Uri]::UnescapeDataString($Matches[1])
                }
            }
        }
        if (-not $tag) {
            throw "Could not reach GitHub Releases for $RepoName ($apiErr)."
        }
        $name = "DiaTuneups-Windows-$tag.zip"
        return [pscustomobject]@{
            Tag         = $tag
            AssetName   = $name
            AssetUrl    = "https://github.com/$RepoName/releases/download/$tag/$name"
            AssetSize   = 0
            Sha256      = ''
            SumsUrl     = "https://github.com/$RepoName/releases/download/$tag/SHA256SUMS.txt"
            Source      = 'redirect'
        }
    }
}

function Get-ExpectedHashFromSums {
    param([string]$SumsUrl, [string]$AssetName)
    if (-not $SumsUrl) { return '' }
    try {
        $text = (Invoke-WebRequest -Uri $SumsUrl -Headers (Get-GitHubHeaders) -UseBasicParsing -TimeoutSec 20).Content
        if ($text -is [byte[]]) { $text = [System.Text.Encoding]::UTF8.GetString($text) }
        foreach ($line in ($text -split '\r?\n')) {
            if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?(.+?)\s*$') {
                if ([System.IO.Path]::GetFileName($Matches[2]) -ieq $AssetName) {
                    return $Matches[1].ToLowerInvariant()
                }
            }
        }
    } catch {
        Write-Log "Could not fetch SHA256SUMS.txt ($($_.Exception.Message)); continuing."
    }
    return ''
}

function Install-StagedDirectory {
    param(
        [string]$SourceRoot,
        [string]$DestinationRoot,
        [string]$Stamp
    )
    $allFiles = @(Get-ChildItem -LiteralPath $SourceRoot -Recurse -File)
    if ($allFiles.Count -eq 0) {
        throw "Extracted release archive is empty."
    }

    # Validate required files and PE headers before touching the install directory
    $requiredRel = @(
        'diatweaks.cmd',
        'cli\diatweaks.ps1',
        'bin\diatweaks-xaml.dll',
        'bin\diatweaks-watch.exe',
        'bin\diatweaks-loader.exe',
        'patches.json',
        'changelog.json'
    )
    foreach ($req in $requiredRel) {
        $p = Join-Path $SourceRoot $req
        if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
            throw "Release archive is missing required file: $req"
        }
    }
    foreach ($pe in @('bin\diatweaks-xaml.dll', 'bin\diatweaks-watch.exe', 'bin\diatweaks-loader.exe')) {
        if (-not (Test-PeHeader (Join-Path $SourceRoot $pe))) {
            throw "Release archive contains invalid binary: $pe"
        }
    }

    # Determine files to install, skipping protected user-data paths
    $plan = [System.Collections.Generic.List[object]]::new()
    foreach ($f in $allFiles) {
        $rel = $f.FullName.Substring($SourceRoot.Length).TrimStart('\', '/')
        if (Test-ProtectedUserPath $rel) {
            Write-Log "Skipping protected user path: $rel"
            continue
        }
        $dest = Join-Path $DestinationRoot $rel
        $plan.Add([pscustomobject]@{
            Source  = $f.FullName
            Dest    = $dest
            Rel     = $rel
            Tmp     = "$dest.new.$Stamp"
            Bak     = "$dest.bak.$Stamp"
            Existed = (Test-Path -LiteralPath $dest -PathType Leaf)
        })
    }

    $watchPath = Join-Path $DestinationRoot 'bin\diatweaks-watch.exe'
    $watchSrc = Join-Path $SourceRoot 'bin\diatweaks-watch.exe'
    $watchChanged = $true
    if (Test-Path -LiteralPath $watchPath -PathType Leaf) {
        try { $watchChanged = (Get-FileSha256Hex $watchSrc) -ne (Get-FileSha256Hex $watchPath) } catch {}
    }

    $staged = [System.Collections.Generic.List[object]]::new()
    $swapped = [System.Collections.Generic.List[object]]::new()
    $createdDirs = [System.Collections.Generic.List[string]]::new()

    try {
        # Phase 1: stage every file next to its target and verify byte length
        foreach ($item in $plan) {
            $destDir = Split-Path -Parent $item.Dest
            if (-not (Test-Path -LiteralPath $destDir)) {
                New-Item -ItemType Directory -Force -Path $destDir | Out-Null
                $createdDirs.Add($destDir)
            }
            Copy-Item -LiteralPath $item.Source -Destination $item.Tmp -Force -ErrorAction Stop
            $srcLen = (Get-Item -LiteralPath $item.Source).Length
            $tmpLen = (Get-Item -LiteralPath $item.Tmp).Length
            if ($srcLen -ne $tmpLen) {
                throw "Size mismatch while staging $($item.Rel) ($tmpLen != $srcLen)"
            }
            $staged.Add($item)
        }

        # Phase 2: swap staged files into place (moving locked originals to *.bak.<stamp>)
        foreach ($item in $staged) {
            if ($item.Existed) {
                Clear-ReadOnly $item.Dest
                Move-Item -LiteralPath $item.Dest -Destination $item.Bak -Force -ErrorAction Stop
            }
            Move-Item -LiteralPath $item.Tmp -Destination $item.Dest -Force -ErrorAction Stop
            $swapped.Add($item)
        }
    } catch {
        $swapErr = $_.Exception.Message
        Write-Log "ERROR during install ($swapErr); rolling back $($swapped.Count) swapped file(s)..."
        for ($i = $swapped.Count - 1; $i -ge 0; $i--) {
            $item = $swapped[$i]
            try {
                if (Test-Path -LiteralPath $item.Dest -PathType Leaf) {
                    $failedPath = "$($item.Dest).failed.$Stamp"
                    Move-Item -LiteralPath $item.Dest -Destination $failedPath -Force -ErrorAction SilentlyContinue
                    Remove-Item -LiteralPath $failedPath -Force -ErrorAction SilentlyContinue
                }
                if ($item.Existed -and (Test-Path -LiteralPath $item.Bak -PathType Leaf)) {
                    Move-Item -LiteralPath $item.Bak -Destination $item.Dest -Force -ErrorAction Stop
                }
            } catch {
                Write-Log "Rollback warning for $($item.Rel): $($_.Exception.Message)"
            }
        }
        foreach ($item in $staged) {
            if (Test-Path -LiteralPath $item.Tmp -PathType Leaf) {
                Remove-Item -LiteralPath $item.Tmp -Force -ErrorAction SilentlyContinue
            }
        }
        throw "Failed to install update files (rolled back cleanly): $swapErr"
    }

    # Phase 3: remove unlocked backup files (locked DLL/EXE backups stay until next update)
    $lockedBackups = 0
    foreach ($item in $swapped) {
        if ($item.Existed -and (Test-Path -LiteralPath $item.Bak -PathType Leaf)) {
            try {
                Remove-Item -LiteralPath $item.Bak -Force -ErrorAction Stop
            } catch {
                $lockedBackups++
                Write-Log "Kept locked backup for next update: $($item.Bak)"
            }
        }
    }
    Write-Log "Installed $($swapped.Count) file(s) (locked backups kept: $lockedBackups)."
    return [pscustomobject]@{
        FileCount     = $swapped.Count
        LockedBackups = $lockedBackups
        WatchChanged  = $watchChanged
    }
}

function Invoke-GitUpdate {
    param([string]$Root, [string]$Stamp)
    Write-Log "Mode: git (branch=$Branch, remote=origin)"
    $git = Get-Command git -ErrorAction SilentlyContinue
    if (-not $git) {
        throw "git is not installed on PATH."
    }

    Push-Location -LiteralPath $Root
    try {
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try {
            $curBranch = (& git rev-parse --abbrev-ref HEAD 2>$null | Out-String).Trim()
            $beforeSha = (& git rev-parse HEAD 2>$null | Out-String).Trim()
            $beforeShort = if ($beforeSha.Length -ge 7) { $beforeSha.Substring(0, 7) } else { $beforeSha }

            Set-Status "Checking GitHub ($Branch)..."
            $fetchLines = & git fetch --tags origin $Branch 2>&1
            $fetchCode = $LASTEXITCODE
            $fetchOut = ($fetchLines | ForEach-Object { "$_" }) -join "`n"
            Write-Log "git fetch (exit=$fetchCode): $fetchOut"
            if ($fetchCode -ne 0) {
                throw "git fetch failed (exit $fetchCode): $fetchOut"
            }

            $remoteSha = (& git rev-parse "origin/$Branch" 2>$null | Out-String).Trim()
            $remoteShort = if ($remoteSha.Length -ge 7) { $remoteSha.Substring(0, 7) } else { $remoteSha }
            Write-Log "branch=$curBranch local=$beforeSha remote=$remoteSha"

            if ($CheckOnly) {
                if ($beforeSha -and $remoteSha -and $beforeSha -ne $remoteSha) {
                    Set-Status "Update available: $remoteShort (installed: $beforeShort)."
                } else {
                    Set-Status "Already up to date ($beforeShort)."
                }
                return
            }

            $afterSha = $beforeSha
            if ($beforeSha -ne $remoteSha) {
                if ($curBranch -eq 'HEAD') {
                    throw "Repository is on a detached HEAD. Checkout '$Branch' first or use -Mode release."
                }
                if ($curBranch -ne $Branch) {
                    throw "Repository is on branch '$curBranch', not '$Branch'. Switch branches or use -Mode release."
                }
                $dirtyTracked = (& git diff --name-only 2>$null | Out-String).Trim()
                if ($dirtyTracked) {
                    throw "Local tracked files have uncommitted changes. Commit/stash them before pulling."
                }
                Set-Status "Pulling latest commits ($remoteShort)..."
                $pullLines = & git pull --ff-only origin $Branch 2>&1
                $pullCode = $LASTEXITCODE
                $pullOut = ($pullLines | ForEach-Object { "$_" }) -join "`n"
                Write-Log "git pull (exit=$pullCode): $pullOut"
                if ($pullCode -ne 0) {
                    throw "git pull failed (exit $pullCode): $pullOut"
                }
                $afterSha = (& git rev-parse HEAD 2>$null | Out-String).Trim()
            }
        } finally {
            $ErrorActionPreference = $prevEap
        }

        $afterShort = if ($afterSha.Length -ge 7) { $afterSha.Substring(0, 7) } else { $afterSha }
        $missingBin = @('bin\diatweaks-xaml.dll', 'bin\diatweaks-watch.exe', 'bin\diatweaks-loader.exe') |
            Where-Object { -not (Test-Path -LiteralPath (Join-Path $Root $_) -PathType Leaf) }
        $needsBuild = $Force -or ($beforeSha -ne $afterSha) -or ($missingBin.Count -gt 0)

        if (-not $needsBuild) {
            Sync-StateChangelog -Root $Root
            Set-Status "Already up to date ($afterShort)."
            return
        }

        $buildScript = Join-Path $Root 'scripts\build.ps1'
        if (-not (Test-Path -LiteralPath $buildScript -PathType Leaf)) {
            throw "Missing scripts\build.ps1 in $Root"
        }

        $watchExe = Join-Path $Root 'bin\diatweaks-watch.exe'
        $watcherWasRunning = Test-WatcherRunning -ExePath $watchExe
        $oldWatchHash = if (Test-Path -LiteralPath $watchExe -PathType Leaf) { Get-FileSha256Hex $watchExe } else { '' }

        Set-Status "Building binaries ($afterShort)..."
        $psExe = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
        if (-not (Test-Path -LiteralPath $psExe)) { $psExe = 'powershell.exe' }
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try {
            $buildLines = & $psExe -NoLogo -NoProfile -ExecutionPolicy Bypass -File $buildScript -NoKillDia 2>&1
            $buildCode = $LASTEXITCODE
        } finally {
            $ErrorActionPreference = $prevEap
        }
        $buildOut = ($buildLines | ForEach-Object { "$_" }) -join "`n"
        Write-Log "build (exit=$buildCode): $buildOut"
        if ($buildCode -ne 0) {
            throw "Build failed (exit $buildCode). Check $logPath."
        }

        $newWatchHash = if (Test-Path -LiteralPath $watchExe -PathType Leaf) { Get-FileSha256Hex $watchExe } else { '' }
        Restart-WatcherIfNeeded -Root $Root -WasRunning $watcherWasRunning -Changed ($oldWatchHash -ne $newWatchHash)
        Sync-StateChangelog -Root $Root

        if ($beforeSha -ne $afterSha) {
            Set-Status "Updated to $afterShort. Restart Dia to load the new build."
        } else {
            Set-Status "Rebuilt $afterShort. Restart Dia to load the new build."
        }
    } finally {
        Pop-Location
    }
}

function Invoke-ReleaseUpdate {
    param([string]$Root, [string]$Stamp)
    Enable-ModernTls
    $localVer = Get-LocalVersion -Root $Root
    Write-Log "Mode: release (repo=$Repo, localVer='$localVer', targetTag='$TargetTag', zipPath='$ZipPath')"

    $tmpDir = Join-Path $env:TEMP ("diatweaks-update-" + $Stamp + "-" + $PID)
    $extractDir = Join-Path $tmpDir 'extract'
    New-Item -ItemType Directory -Force -Path $extractDir | Out-Null

    try {
        $archivePath = ''
        $tag = $TargetTag
        $expectedHash = if ($ExpectedSha256) { $ExpectedSha256.Trim().ToLowerInvariant() } else { '' }

        if ($ZipPath) {
            $resolvedZip = (Resolve-Path -LiteralPath $ZipPath -ErrorAction Stop).ProviderPath
            $archivePath = $resolvedZip
            if (-not $tag) {
                $zipName = [System.IO.Path]::GetFileNameWithoutExtension($resolvedZip)
                if ($zipName -match '^DiaTuneups-Windows-(.+)$') { $tag = $Matches[1] } else { $tag = $zipName }
            }
            Write-Log "Using local archive: $archivePath (tag=$tag)"
        } else {
            Set-Status "Checking GitHub Releases..."
            $meta = Resolve-ReleaseMetadata -RepoName $Repo -TagOverride $TargetTag
            $tag = $meta.Tag
            Write-Log "Resolved release: tag=$tag asset=$($meta.AssetName) size=$($meta.AssetSize) source=$($meta.Source)"

            $cmp = if ($localVer) { Compare-SemVer -Left $tag -Right $localVer } else { 1 }
            if ($CheckOnly) {
                if ($cmp -gt 0) {
                    $localLabel = if ($localVer) { "v$localVer" } else { 'unknown' }
                    Set-Status "Update available: $tag (installed: $localLabel)."
                } else {
                    Set-Status "Already up to date ($tag)."
                }
                return
            }

            if (-not $Force -and -not $TargetTag -and $localVer -and $cmp -le 0) {
                Sync-StateChangelog -Root $Root
                Set-Status "Already up to date ($tag)."
                return
            }

            $archivePath = Join-Path $tmpDir $meta.AssetName
            $sizeText = if ($meta.AssetSize -gt 0) { "$([Math]::Round($meta.AssetSize / 1MB, 2)) MB" } else { "release zip" }
            Set-Status "Downloading $tag ($sizeText)..."
            Write-Log "Downloading $($meta.AssetUrl) -> $archivePath"
            Invoke-WebRequest -Uri $meta.AssetUrl -OutFile $archivePath -Headers (Get-GitHubHeaders) -UseBasicParsing -TimeoutSec 120

            if ($meta.AssetSize -gt 0) {
                $gotSize = (Get-Item -LiteralPath $archivePath).Length
                if ($gotSize -ne $meta.AssetSize) {
                    throw "Downloaded archive size mismatch ($gotSize != $($meta.AssetSize))."
                }
            }

            if (-not $expectedHash) { $expectedHash = $meta.Sha256 }
            if (-not $expectedHash -and $meta.SumsUrl) {
                $expectedHash = Get-ExpectedHashFromSums -SumsUrl $meta.SumsUrl -AssetName $meta.AssetName
            }
        }

        if ($CheckOnly) {
            $cmp = if ($localVer) { Compare-SemVer -Left $tag -Right $localVer } else { 1 }
            if ($cmp -gt 0) {
                $localLabel = if ($localVer) { "v$localVer" } else { 'unknown' }
                Set-Status "Update available: $tag (installed: $localLabel)."
            } else {
                Set-Status "Already up to date ($tag)."
            }
            return
        }

        if ($expectedHash) {
            Set-Status "Verifying package checksum..."
            $actualHash = Get-FileSha256Hex $archivePath
            Write-Log "SHA-256 expected=$expectedHash actual=$actualHash"
            if ($actualHash -ne $expectedHash) {
                throw "SHA-256 checksum mismatch for $tag (expected $($expectedHash.Substring(0, 12))..., got $($actualHash.Substring(0, 12))...)."
            }
        } else {
            Write-Log "No SHA-256 digest available for $tag; skipping checksum check."
        }

        Set-Status "Extracting $tag..."
        Expand-ReleaseZipSafe -ArchivePath $archivePath -DestinationDir $extractDir

        # Handle zip with or without single top-level folder
        $sourceRoot = $extractDir
        $topItems = @(Get-ChildItem -LiteralPath $extractDir)
        if ($topItems.Count -eq 1 -and $topItems[0].PSIsContainer -and -not (Test-Path -LiteralPath (Join-Path $extractDir 'diatweaks.cmd'))) {
            $sourceRoot = $topItems[0].FullName
        }

        # Clear Mark-of-the-Web so LoadLibraryW / helpers never trigger security warnings
        Get-ChildItem -LiteralPath $sourceRoot -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object {
            Unblock-File -LiteralPath $_.FullName -ErrorAction SilentlyContinue
        }

        $watchExe = Join-Path $Root 'bin\diatweaks-watch.exe'
        $watcherWasRunning = Test-WatcherRunning -ExePath $watchExe

        Set-Status "Installing $tag..."
        $installResult = Install-StagedDirectory -SourceRoot $sourceRoot -DestinationRoot $Root -Stamp $Stamp

        # Stamp VERSION if archive didn't include one (e.g. older releases)
        $verPath = Join-Path $Root 'VERSION'
        if (-not (Test-Path -LiteralPath (Join-Path $sourceRoot 'VERSION') -PathType Leaf) -and $tag) {
            $cleanTag = $tag -replace '^[vV]', ''
            if ($cleanTag -match '^\d+\.\d+') {
                [System.IO.File]::WriteAllText($verPath, "$cleanTag`n", $utf8NoBom)
            }
        }

        Sync-StateChangelog -Root $Root
        Restart-WatcherIfNeeded -Root $Root -WasRunning $watcherWasRunning -Changed $installResult.WatchChanged

        Set-Status "Updated to $tag. Restart Dia to load the new build."
    } finally {
        Remove-Item -LiteralPath $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# --- Main ------------------------------------------------------------------

try {
    $InstallRoot = [System.IO.Path]::GetFullPath($InstallRoot)
    if (-not (Test-Path -LiteralPath $InstallRoot -PathType Container)) {
        throw "Install folder not found: $InstallRoot"
    }

    $localVer = Get-LocalVersion -Root $InstallRoot
    $stamp = Get-Date -Format 'yyyyMMddHHmmss'
    $header = "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') Starting update in $InstallRoot (localVer='$localVer', mode=$Mode, repo=$Repo, targetTag='$TargetTag', checkOnly=$CheckOnly, force=$Force)"
    [System.IO.File]::WriteAllText($logPath, $header + "`r`n", $utf8NoBom)

    Cleanup-OldArtifacts -Root $InstallRoot

    $effectiveMode = $Mode
    if ($effectiveMode -eq 'auto') {
        if ($ZipPath -or $TargetTag) {
            $effectiveMode = 'release'
        } elseif (Test-Path -LiteralPath (Join-Path $InstallRoot '.git')) {
            $effectiveMode = 'git'
        } else {
            $effectiveMode = 'release'
        }
    }

    if ($effectiveMode -eq 'git') {
        Invoke-GitUpdate -Root $InstallRoot -Stamp $stamp
    } else {
        Invoke-ReleaseUpdate -Root $InstallRoot -Stamp $stamp
    }
    exit 0
} catch {
    $msg = ($_.Exception.Message -replace '[\r\n]+', ' ').Trim()
    if ($msg.Length -gt 220) { $msg = $msg.Substring(0, 220) + '...' }
    Write-Log "FATAL: $($_.Exception.ToString())"
    Set-Status "Update failed: $msg"
    exit 1
}
