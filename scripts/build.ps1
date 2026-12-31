# build.ps1 - builds the Dia Tune-ups watcher, XAML helper DLL, and loader.
#
# Uses the Visual Studio C++ toolchain when installed, and falls back to MinGW's
# g++ for diatweaks-watch.exe otherwise. Outputs go to bin\.
#
# Builds to temporary *.new.* filenames first, then swaps atomically into place.
# Locked running binaries are moved aside to *.old.<timestamp> so live updates
# succeed without killing Dia.

[CmdletBinding()]
param(
    [switch]$SkipAgent,
    [switch]$NoKillDia
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$source = Join-Path $root 'src\agent\diatweaks-agent.cpp'
$outDir = Join-Path $root 'bin'
$objDir = Join-Path $outDir 'obj'
$exe = Join-Path $outDir 'diatweaks-watch.exe'
$stamp = Get-Date -Format 'yyyyMMddHHmmss'

if (-not (Test-Path -LiteralPath $source)) {
    throw "Missing source: $source"
}

New-Item -ItemType Directory -Force -Path $outDir, $objDir | Out-Null

# Clean up unlocked leftovers from prior swaps
foreach ($pattern in @('*.old.*', '*.bak.*', '*.new.*', '*.failed.*')) {
    Get-ChildItem -LiteralPath $outDir -Filter $pattern -File -ErrorAction SilentlyContinue | ForEach-Object {
        Remove-Item -LiteralPath $_.FullName -Force -ErrorAction SilentlyContinue
    }
}

# A running helper locks the old exe on Windows unless we swap it aside.
if (-not $NoKillDia) {
    Get-Process -Name 'diatweaks-watch', 'diatweaks-agent', 'Dia' -ErrorAction SilentlyContinue |
        Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 300
}

function Install-BuiltBinary {
    param(
        [Parameter(Mandatory)][string]$StagingPath,
        [Parameter(Mandatory)][string]$FinalPath,
        [Parameter(Mandatory)][string]$Stamp
    )
    if (-not (Test-Path -LiteralPath $StagingPath -PathType Leaf)) {
        throw "The build finished but $StagingPath is missing."
    }

    $name = Split-Path -Leaf $FinalPath
    if (-not (Test-Path -LiteralPath $FinalPath -PathType Leaf)) {
        Move-Item -LiteralPath $StagingPath -Destination $FinalPath -Force -ErrorAction Stop
        return
    }

    try {
        Copy-Item -LiteralPath $StagingPath -Destination $FinalPath -Force -ErrorAction Stop
        Remove-Item -LiteralPath $StagingPath -Force -ErrorAction SilentlyContinue
    } catch {
        $bak = "$FinalPath.old.$Stamp"
        Move-Item -LiteralPath $FinalPath -Destination $bak -Force -ErrorAction Stop
        Move-Item -LiteralPath $StagingPath -Destination $FinalPath -Force -ErrorAction Stop
        Write-Host "Swapped locked $name (old copy moved to $(Split-Path -Leaf $bak))." -ForegroundColor Yellow
    }
}

function Find-VcVars {
    $programFilesX86 = [Environment]::GetFolderPath('ProgramFilesX86')
    $programFiles = [Environment]::GetFolderPath('ProgramFiles')

    $vswhere = Join-Path $programFilesX86 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $install = & $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath 2>$null
        if ($install) {
            $candidate = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }

    $editions = @('Community', 'Professional', 'Enterprise', 'BuildTools')
    $versions = @('2022', '2019', '2017')
    foreach ($version in $versions) {
        foreach ($edition in $editions) {
            $candidate = Join-Path $programFiles "Microsoft Visual Studio\$version\$edition\VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path -LiteralPath $candidate) { return $candidate }
            $candidate = Join-Path $programFilesX86 "Microsoft Visual Studio\$version\$edition\VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }

    # Preview / Insider installs use a version-numbered folder.
    $known = @(
        (Join-Path $programFilesX86 'Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat'),
        (Join-Path $programFilesX86 'Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat')
    )
    foreach ($candidate in $known) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }

    return $null
}

$vcvars = Find-VcVars

if (-not $SkipAgent) {
    $exeStaging = Join-Path $outDir "diatweaks-watch.new.$stamp.exe"
    if ($vcvars) {
        Write-Host "Using $vcvars"

        $batch = Join-Path $env:TEMP "diatweaks-build-$PID.bat"
        $lines = @(
            '@echo off',
            'setlocal',
            "call `"$vcvars`" >nul",
            'if errorlevel 1 exit /b 1',
            "cd /d `"$objDir`"",
            "cl /nologo /std:c++17 /O2 /MT /EHsc /DUNICODE /D_UNICODE /DDIA_TWEAKS_WINDOWLESS /Fo`"$objDir/`" /Fe:`"$exeStaging`" `"$source`" /link /SUBSYSTEM:WINDOWS user32.lib shell32.lib ole32.lib"
        )
        [System.IO.File]::WriteAllLines($batch, $lines, [System.Text.UTF8Encoding]::new($false))

        try {
            & cmd.exe /c $batch
            if ($LASTEXITCODE -ne 0) {
                throw "diatweaks-watch.exe build failed (exit code $LASTEXITCODE)."
            }
        } finally {
            Remove-Item -LiteralPath $batch -Force -ErrorAction SilentlyContinue
        }
    } else {
        $gpp = Get-Command 'g++' -ErrorAction SilentlyContinue
        if (-not $gpp) {
            throw @'
Couldn't find a C++ compiler.
Install "Desktop development with C++" from the Visual Studio Build Tools:
https://visualstudio.microsoft.com/visual-cpp-build-tools/
Then run scripts\build.ps1 again.
'@
        }

        Write-Host "Using $($gpp.Source)"
        & $gpp.Source -std=c++17 -O2 -static -municode -o $exeStaging $source
        if ($LASTEXITCODE -ne 0) {
            throw "g++ failed with exit code $LASTEXITCODE."
        }
    }

    Install-BuiltBinary -StagingPath $exeStaging -FinalPath $exe -Stamp $stamp

    # Intermediate files are not useful at runtime.
    Get-ChildItem -LiteralPath $objDir -Filter '*.obj' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue

    $size = [Math]::Round((Get-Item -LiteralPath $exe).Length / 1KB, 1)
    Write-Host "Built $exe ($size KB)" -ForegroundColor Green
}

# --- The XAML tweak DLL and injector ---------------------------------------

function Find-Projection {
    $candidates = @()
    if ($env:DIA_TWEAKS_PROJECTION) { $candidates += $env:DIA_TWEAKS_PROJECTION }
    $candidates += (Join-Path $root 'src\xaml\projection')
    $candidates += 'C:\Users\Jinansh\dia-win\cpx'
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath (Join-Path $candidate 'winrt\Microsoft.UI.Xaml.h'))) {
            return $candidate
        }
    }
    return $null
}

function Find-CppWinrtSdk {
    $base = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits\10\Include'
    if (-not (Test-Path -LiteralPath $base)) { return $null }
    foreach ($version in (Get-ChildItem -LiteralPath $base -Directory | Sort-Object Name -Descending)) {
        $candidate = Join-Path $version.FullName 'cppwinrt'
        if (Test-Path -LiteralPath (Join-Path $candidate 'winrt\base.h')) { return $candidate }
    }
    return $null
}

$xamlSource = Join-Path $root 'src\xaml\diatweaks-xaml.cpp'
$advancedColorsSource = Join-Path $root 'src\xaml\advancedcolors.cpp'
$peekSource = Join-Path $root 'src\xaml\peek.cpp'
$devModeSource = Join-Path $root 'src\xaml\devmode.cpp'
$boostsSource = Join-Path $root 'src\xaml\boosts.cpp'
$cdpSource = Join-Path $root 'src\xaml\cdp.cpp'
$fontsSource = Join-Path $root 'src\xaml\fonts.cpp'
$historySource = Join-Path $root 'src\xaml\history.cpp'
$localTweaksSource = Join-Path $root 'src\xaml\localtweaks.cpp'
$xamlDef = Join-Path $root 'src\xaml\diatweaks-xaml.def'
$injectSource = Join-Path $root 'src\injector\diatweaks-inject.cpp'
$dll = Join-Path $outDir 'diatweaks-xaml.dll'
$injector = Join-Path $outDir 'diatweaks-loader.exe'

if (-not $vcvars) {
    Write-Warning 'Visual Studio C++ tools were not found; skipping diatweaks-xaml.dll and the injector.'
} else {
    $projection = Find-Projection
    $cppwinrt = Find-CppWinrtSdk
    if (-not $projection) {
        throw @'
Couldn't find the WinUI projection headers.
Set DIA_TWEAKS_PROJECTION to a folder containing winrt\Microsoft.UI.Xaml.h,
or put them in src\xaml\projection.
'@
    }
    if (-not $cppwinrt) {
        throw 'Couldn''t find the Windows SDK cppwinrt headers (Windows Kits\10\Include\*\cppwinrt).'
    }

    Write-Host "XAML projection: $projection"
    Write-Host "Windows SDK: $cppwinrt"

    $agentScript = Join-Path $root 'cli\lib\agent.ps1'
    $binAgentScript = Join-Path $outDir 'diatweaks-agent.ps1'
    if (Test-Path -LiteralPath $agentScript) {
        Copy-Item -LiteralPath $agentScript -Destination $binAgentScript -Force
    }

    $dllStaging = Join-Path $outDir "diatweaks-xaml.new.$stamp.dll"
    $injectorStaging = Join-Path $outDir "diatweaks-loader.new.$stamp.exe"

    $batch = Join-Path $env:TEMP "diatweaks-xaml-build-$PID.bat"
    $lines = @(
        '@echo off',
        'setlocal',
        "call `"$vcvars`" >nul",
        'if errorlevel 1 exit /b 1',
        "cd /d `"$objDir`"",
        "cl /nologo /LD /std:c++20 /EHsc /MT /O2 /W3 /bigobj /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /I`"$projection`" /I`"$cppwinrt`" `"$xamlSource`" `"$advancedColorsSource`" `"$peekSource`" `"$devModeSource`" `"$boostsSource`" `"$cdpSource`" `"$fontsSource`" `"$historySource`" `"$localTweaksSource`" /Fe:`"$dllStaging`" /link /DEF:`"$xamlDef`" /SUBSYSTEM:WINDOWS ole32.lib oleaut32.lib runtimeobject.lib windowsapp.lib user32.lib dwmapi.lib shell32.lib gdi32.lib gdiplus.lib d3d11.lib dcomp.lib d2d1.lib dwrite.lib comctl32.lib msimg32.lib dxgi.lib windowscodecs.lib winhttp.lib ws2_32.lib",
        'if errorlevel 1 exit /b 3',
        "cl /nologo /std:c++17 /EHsc /MT /O2 /W3 /DUNICODE /D_UNICODE `"$injectSource`" /Fe:`"$injectorStaging`"",
        'exit /b %ERRORLEVEL%'
    )
    [System.IO.File]::WriteAllLines($batch, $lines, [System.Text.UTF8Encoding]::new($false))

    if (-not $NoKillDia) {
        Get-Process -Name 'Dia' -ErrorAction SilentlyContinue |
            Stop-Process -Force -ErrorAction SilentlyContinue
    }
    try {
        & cmd.exe /c $batch
        if ($LASTEXITCODE -ne 0) {
            throw "The XAML build failed (exit code $LASTEXITCODE)."
        }
    } finally {
        Remove-Item -LiteralPath $batch -Force -ErrorAction SilentlyContinue
    }

    Install-BuiltBinary -StagingPath $dllStaging -FinalPath $dll -Stamp $stamp
    Install-BuiltBinary -StagingPath $injectorStaging -FinalPath $injector -Stamp $stamp

    # Remove stale link artifacts and any leftover diatweaks-xaml-test.* files
    Get-ChildItem -LiteralPath $outDir -File -ErrorAction SilentlyContinue |
        Where-Object {
            $_.Name -like 'diatweaks-xaml.new.*' -or
            $_.Name -like 'diatweaks-loader.new.*' -or
            $_.Name -like 'diatweaks-watch.new.*' -or
            $_.Name -like 'diatweaks-xaml-test.*'
        } |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $objDir -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -in @('.obj', '.exp', '.lib') } |
        Remove-Item -Force -ErrorAction SilentlyContinue

    $changelogSource = Join-Path $root 'changelog.json'
    if (Test-Path -LiteralPath $changelogSource) {
        Copy-Item -LiteralPath $changelogSource -Destination (Join-Path $outDir 'changelog.json') -Force
        $stateDir = Join-Path $env:LOCALAPPDATA 'DiaTweaks'
        if (-not (Test-Path -LiteralPath $stateDir)) {
            New-Item -ItemType Directory -Force -Path $stateDir | Out-Null
        }
        Copy-Item -LiteralPath $changelogSource -Destination (Join-Path $stateDir 'changelog.json') -Force
    }
    $versionSource = Join-Path $root 'VERSION'
    if (Test-Path -LiteralPath $versionSource) {
        Copy-Item -LiteralPath $versionSource -Destination (Join-Path $outDir 'VERSION') -Force
    }

    foreach ($artifact in @($dll, $injector)) {
        $size = [Math]::Round((Get-Item -LiteralPath $artifact).Length / 1KB, 1)
        Write-Host "Built $artifact ($size KB)" -ForegroundColor Green
    }
}
