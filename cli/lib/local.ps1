# local.ps1 - manage and build local tweaks for DiaTweaks-Windows.

function Get-LocalDir {
    $dir = Join-Path $script:StateDir 'local'
    if (-not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }
    return $dir
}

function Get-LocalStatePath {
    return (Join-Path $script:StateDir 'local-state.json')
}

function Read-LocalState {
    $path = Get-LocalStatePath
    if (-not (Test-Path -LiteralPath $path)) {
        return [PSCustomObject]@{ abiVersion = 1; safeMode = $false; items = @() }
    }
    try {
        return (Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json)
    } catch {
        return [PSCustomObject]@{ abiVersion = 1; safeMode = $false; items = @() }
    }
}

function Find-LocalVcVars {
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
    foreach ($version in @('2022', '2019', '2017')) {
        foreach ($edition in @('Community', 'Professional', 'Enterprise', 'BuildTools')) {
            foreach ($pf in @($programFiles, $programFilesX86)) {
                $candidate = Join-Path $pf "Microsoft Visual Studio\$version\$edition\VC\Auxiliary\Build\vcvars64.bat"
                if (Test-Path -LiteralPath $candidate) { return $candidate }
            }
        }
    }
    foreach ($edition in @('BuildTools', 'Community')) {
        $candidate = Join-Path $programFilesX86 "Microsoft Visual Studio\18\$edition\VC\Auxiliary\Build\vcvars64.bat"
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    return $null
}

function Find-LocalProjection {
    $candidates = @()
    if ($env:DIA_TWEAKS_PROJECTION) { $candidates += $env:DIA_TWEAKS_PROJECTION }
    $candidates += (Join-Path $script:DiaTweaksRoot 'src\xaml\projection')
    $candidates += 'C:\Users\Jinansh\dia-win\cpx'
    foreach ($c in $candidates) {
        if ($c -and (Test-Path -LiteralPath (Join-Path $c 'winrt\Microsoft.UI.Xaml.h'))) {
            return $c
        }
    }
    return $null
}

function Find-LocalCppWinrtSdk {
    $base = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits\10\Include'
    if (-not (Test-Path -LiteralPath $base)) { return $null }
    foreach ($ver in (Get-ChildItem -LiteralPath $base -Directory | Sort-Object Name -Descending)) {
        $c = Join-Path $ver.FullName 'cppwinrt'
        if (Test-Path -LiteralPath (Join-Path $c 'winrt\base.h')) { return $c }
    }
    return $null
}

function Build-LocalTweak {
    param([string[]]$Names)

    $localDir = Get-LocalDir
    $vcvars = Find-LocalVcVars
    if (-not $vcvars) {
        throw "Visual Studio C++ tools were not found. Install Desktop development with C++."
    }
    $sdkInclude = Join-Path $script:DiaTweaksRoot 'src\xaml'
    if (-not (Test-Path -LiteralPath (Join-Path $sdkInclude 'local_sdk.h'))) {
        throw "Missing local_sdk.h in $sdkInclude"
    }
    $projection = Find-LocalProjection
    $cppwinrt = Find-LocalCppWinrtSdk

    $targets = @()
    if ($Names -and $Names.Count -gt 0) {
        foreach ($n in $Names) {
            $dirTarget = Join-Path $localDir $n
            $cppTarget = Join-Path $localDir "$n.cpp"
            if (Test-Path -LiteralPath $dirTarget -PathType Container) {
                $targets += [PSCustomObject]@{ Name = $n; Kind = 'folder'; Path = $dirTarget }
            } elseif (Test-Path -LiteralPath $cppTarget -PathType Leaf) {
                $targets += [PSCustomObject]@{ Name = $n; Kind = 'cpp'; Path = $cppTarget }
            } else {
                throw "Local tweak source not found for '$n' in $localDir"
            }
        }
    } else {
        foreach ($d in (Get-ChildItem -LiteralPath $localDir -Directory | Where-Object { -not $_.Name.StartsWith('.') })) {
            $cpps = @(Get-ChildItem -LiteralPath $d.FullName -Recurse -Filter '*.cpp' -File)
            if ($cpps.Count -gt 0) {
                $targets += [PSCustomObject]@{ Name = $d.Name; Kind = 'folder'; Path = $d.FullName }
            }
        }
        foreach ($f in (Get-ChildItem -LiteralPath $localDir -Filter '*.cpp' -File)) {
            $targets += [PSCustomObject]@{ Name = $f.BaseName; Kind = 'cpp'; Path = $f.FullName }
        }
    }

    if ($targets.Count -eq 0) {
        Write-Info "No local C++ tweak sources found in $localDir."
        return
    }

    $objRoot = Join-Path $localDir '.build'
    New-Item -ItemType Directory -Force -Path $objRoot | Out-Null

    foreach ($t in $targets) {
        Write-Info "Building local tweak '$($t.Name)'..."
        if ($t.Kind -eq 'folder') {
            $sources = @(Get-ChildItem -LiteralPath $t.Path -Recurse -Filter '*.cpp' -File | ForEach-Object { $_.FullName })
            $outDll = Join-Path $t.Path "$($t.Name).dll"
            $extraInc = $t.Path
        } else {
            $sources = @($t.Path)
            $outDll = Join-Path $objRoot "$($t.Name).dll"
            $extraInc = $localDir
        }

        $incFlags = "/I`"$sdkInclude`" /I`"$extraInc`""
        if ($projection) { $incFlags += " /I`"$projection`"" }
        if ($cppwinrt) { $incFlags += " /I`"$cppwinrt`"" }

        $objDir = Join-Path $objRoot $t.Name
        New-Item -ItemType Directory -Force -Path $objDir | Out-Null

        # Use a response file so multi-file local tweaks never hit the cmd.exe line limit.
        # Keep object files under distinct subdirs so identically named .cpp files
        # (e.g. Tasks\LibraryProvider.cpp and Easels\LibraryProvider.cpp) never collide!
        $rspPath = Join-Path $objDir 'sources.rsp'
        $rspLines = New-Object System.Collections.Generic.List[string]
        $rspLines.Add('/nologo')
        $rspLines.Add('/std:c++20')
        $rspLines.Add('/EHsc')
        $rspLines.Add('/MT')
        $rspLines.Add('/O2')
        $rspLines.Add('/W3')
        $rspLines.Add('/bigobj')
        $rspLines.Add('/utf-8')
        $rspLines.Add('/DUNICODE')
        $rspLines.Add('/D_UNICODE')
        $rspLines.Add('/DWIN32_LEAN_AND_MEAN')
        $rspLines.Add('/DDP_LOCAL_TWEAK=1')
        $rspLines.Add("/I`"$sdkInclude`"")
        $rspLines.Add("/I`"$extraInc`"")
        if ($projection) { $rspLines.Add("/I`"$projection`"") }
        if ($cppwinrt) { $rspLines.Add("/I`"$cppwinrt`"") }

        $objList = New-Object System.Collections.Generic.List[string]
        foreach ($src in $sources) {
            $rel = if ($t.Kind -eq 'folder') {
                $src.Substring($t.Path.Length).TrimStart('\', '/')
            } else {
                [System.IO.Path]::GetFileName($src)
            }
            $safeObj = ($rel -replace '[\\/:\s]+', '_') + '.obj'
            $objFile = Join-Path $objDir $safeObj
            $objList.Add($objFile)
        }

        $linkLibs = 'ole32.lib oleaut32.lib runtimeobject.lib windowsapp.lib user32.lib dwmapi.lib shell32.lib shlwapi.lib gdi32.lib gdiplus.lib d2d1.lib dwrite.lib msimg32.lib comctl32.lib comdlg32.lib windowscodecs.lib winhttp.lib'
        $compileBatchLines = New-Object System.Collections.Generic.List[string]
        $compileBatchLines.Add('@echo off')
        $compileBatchLines.Add('setlocal')
        $compileBatchLines.Add("call `"$vcvars`" >nul")
        $compileBatchLines.Add('if errorlevel 1 exit /b 1')
        $compileBatchLines.Add("cd /d `"$objDir`"")
        $baseRsp = $rspLines -join "`r`n"
        [System.IO.File]::WriteAllText($rspPath, $baseRsp, [System.Text.UTF8Encoding]::new($false))

        # Compile each source with a unique object filename (parallel batch with /MP when safe isn't possible per-/Fo, so group by subdir).
        $groups = @{}
        for ($i = 0; $i -lt $sources.Count; $i++) {
            $dir = Split-Path -Parent $sources[$i]
            if (-not $groups.ContainsKey($dir)) {
                $groups[$dir] = New-Object System.Collections.Generic.List[string]
            }
            $groups[$dir].Add($sources[$i])
        }
        $linkRsp = Join-Path $objDir 'link.rsp'
        $linkLines = New-Object System.Collections.Generic.List[string]
        $linkLines.Add('/NOLOGO')
        $linkLines.Add('/DLL')
        $linkLines.Add('/SUBSYSTEM:WINDOWS')
        $linkLines.Add("/OUT:`"$outDll`"")

        $grpIdx = 0
        foreach ($entry in $groups.GetEnumerator()) {
            $grpIdx++
            $subObj = Join-Path $objDir ("g$grpIdx")
            New-Item -ItemType Directory -Force -Path $subObj | Out-Null
            $grpRsp = Join-Path $objDir ("compile_g$grpIdx.rsp")
            $grpLines = New-Object System.Collections.Generic.List[string]
            $grpLines.Add("@`"$rspPath`"")
            $grpLines.Add('/c')
            $grpLines.Add('/MP')
            $grpLines.Add("/Fo`"$subObj\\`"")
            foreach ($s in $entry.Value) {
                $grpLines.Add("`"$s`"")
                $objName = [System.IO.Path]::GetFileNameWithoutExtension($s) + '.obj'
                $linkLines.Add("`"" + (Join-Path $subObj $objName) + "`"")
            }
            [System.IO.File]::WriteAllText($grpRsp, ($grpLines -join "`r`n"), [System.Text.UTF8Encoding]::new($false))
            $compileBatchLines.Add("cl @`"$grpRsp`"")
            $compileBatchLines.Add('if errorlevel 1 exit /b %ERRORLEVEL%')
        }
        foreach ($lib in ($linkLibs -split '\s+')) {
            if ($lib) { $linkLines.Add($lib) }
        }
        [System.IO.File]::WriteAllText($linkRsp, ($linkLines -join "`r`n"), [System.Text.UTF8Encoding]::new($false))
        $compileBatchLines.Add("link @`"$linkRsp`"")
        $compileBatchLines.Add('exit /b %ERRORLEVEL%')

        $batch = Join-Path $env:TEMP "diatweaks-local-$($t.Name).bat"
        [System.IO.File]::WriteAllLines($batch, $compileBatchLines, [System.Text.UTF8Encoding]::new($false))
        & cmd.exe /c $batch
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to build local tweak '$($t.Name)' (cl/link exited with $LASTEXITCODE)."
        }
        Write-Success "Built $outDll"
    }
}

function Invoke-LocalList {
    $state = Read-LocalState
    $items = @($state.items)
    if ($items.Count -eq 0) {
        Write-Info "There are no local tweaks. Add one with ``diatweaks local add <path>``."
        return
    }
    foreach ($item in $items) {
        $keys = @($item.patches | ForEach-Object { $_.key })
        $keyText = if ($keys.Count -gt 0) { "  ($($keys -join ', '))" } else { '' }
        $statusText = switch ($item.status) {
            'loaded' { 'loaded' }
            'ready' { 'ready - relaunch Dia' }
            'incompatible' { 'incompatible' }
            default { 'build failed' }
        }
        Write-Info ("{0,-18} {1,-8} {2}{3}" -f $item.id, $item.kind, $statusText, $keyText)
        if ($item.error) {
            Write-Warn "                   $($item.error)"
        }
    }
}

function Invoke-LocalAdd {
    param([string]$SourcePath)

    if (-not $SourcePath) {
        throw "Usage: diatweaks local add <path-to-dll|cpp|folder|zip>"
    }
    if (-not (Test-Path -LiteralPath $SourcePath)) {
        throw "Path not found: $SourcePath"
    }

    $localDir = Get-LocalDir
    $item = Get-Item -LiteralPath $SourcePath
    $nameToBuild = $null

    if ($item.PSIsContainer) {
        $dest = Join-Path $localDir $item.Name
        if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
        Copy-Item -LiteralPath $item.FullName -Destination $dest -Recurse -Force
        Write-Success "Added folder $($item.Name) to $localDir"
        $cpps = @(Get-ChildItem -LiteralPath $dest -Recurse -Filter '*.cpp' -File)
        if ($cpps.Count -gt 0) { $nameToBuild = $item.Name }
    } elseif ($item.Extension -ieq '.zip') {
        $name = $item.BaseName
        $dest = Join-Path $localDir $name
        if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
        Expand-Archive -LiteralPath $item.FullName -DestinationPath $dest -Force
        # Handle single nested folder inside zip
        $entries = @(Get-ChildItem -LiteralPath $dest)
        if ($entries.Count -eq 1 -and $entries[0].PSIsContainer -and $entries[0].Name -eq $name) {
            $nested = $entries[0].FullName
            Get-ChildItem -LiteralPath $nested -Force | Move-Item -Destination $dest -Force
            Remove-Item -LiteralPath $nested -Force
        }
        Write-Success "Unpacked $name to $dest"
        $cpps = @(Get-ChildItem -LiteralPath $dest -Recurse -Filter '*.cpp' -File)
        if ($cpps.Count -gt 0) { $nameToBuild = $name }
    } elseif ($item.Extension -ieq '.dll') {
        $dest = Join-Path $localDir $item.Name
        Copy-Item -LiteralPath $item.FullName -Destination $dest -Force
        Write-Success "Added $($item.Name) to $localDir"
    } elseif ($item.Extension -ieq '.cpp') {
        $dest = Join-Path $localDir $item.Name
        Copy-Item -LiteralPath $item.FullName -Destination $dest -Force
        Write-Success "Added $($item.Name) to $localDir"
        $nameToBuild = $item.BaseName
    } else {
        throw "Unsupported local tweak type '$($item.Extension)'. Use .dll, .cpp, folder, or .zip."
    }

    if ($nameToBuild) {
        Build-LocalTweak -Names @($nameToBuild)
    }
    Write-Info "Relaunch Dia (or run ``diatweaks launch``) to load it."
}

function Invoke-LocalRemove {
    param([string]$Name)
    if (-not $Name) { throw "Usage: diatweaks local remove <name>" }
    $localDir = Get-LocalDir
    $removed = $false
    foreach ($candidate in @(
        (Join-Path $localDir $Name),
        (Join-Path $localDir "$Name.dll"),
        (Join-Path $localDir "$Name.cpp"),
        (Join-Path $localDir ".build\$Name.dll")
    )) {
        if (Test-Path -LiteralPath $candidate) {
            Remove-Item -LiteralPath $candidate -Recurse -Force
            $removed = $true
        }
    }
    if (-not $removed) {
        throw "No local tweak named '$Name' found in $localDir."
    }
    Write-Success "Removed local tweak '$Name'. Relaunch Dia to update."
}

function Invoke-LocalExport {
    param([string]$Name)
    if (-not $Name) { throw "Usage: diatweaks local export <name>" }
    $localDir = Get-LocalDir
    $src = Join-Path $localDir $Name
    if (-not (Test-Path -LiteralPath $src)) {
        throw "Local tweak folder '$Name' not found in $localDir."
    }
    $desktop = [Environment]::GetFolderPath('Desktop')
    $dest = Join-Path $desktop "$Name.zip"
    if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Force }
    Compress-Archive -Path $src -DestinationPath $dest -Force
    Write-Success "Exported $Name to $dest"
}

function Invoke-LocalDoctor {
    $localDir = Get-LocalDir
    $vcvars = Find-LocalVcVars
    $proj = Find-LocalProjection
    $winrt = Find-LocalCppWinrtSdk
    $sdk = Join-Path $script:DiaTweaksRoot 'src\xaml\local_sdk.h'

    Write-Info "Local folder:     $localDir"
    Write-Info ("SDK header:       {0}" -f $(if (Test-Path -LiteralPath $sdk) { $sdk } else { 'MISSING' }))
    Write-Info ("MSVC toolchain:   {0}" -f $(if ($vcvars) { $vcvars } else { 'NOT FOUND' }))
    Write-Info ("WinUI projection: {0}" -f $(if ($proj) { $proj } else { 'NOT FOUND' }))
    Write-Info ("CppWinRT SDK:     {0}" -f $(if ($winrt) { $winrt } else { 'NOT FOUND' }))
    Write-Info ''
    Invoke-LocalList
}

function Invoke-LocalCommand {
    param([string[]]$ArgsList)

    $sub = if ($ArgsList.Count -gt 0) { $ArgsList[0].ToLowerInvariant() } else { 'list' }
    $rest = if ($ArgsList.Count -gt 1) { @($ArgsList[1..($ArgsList.Count - 1)]) } else { @() }

    switch ($sub) {
        'list' { Invoke-LocalList }
        'add' { Invoke-LocalAdd -SourcePath ($rest | Select-Object -First 1) }
        'build' { Build-LocalTweak -Names $rest }
        'remove' { Invoke-LocalRemove -Name ($rest | Select-Object -First 1) }
        'open' { Start-Process explorer.exe (Get-LocalDir) }
        'export' { Invoke-LocalExport -Name ($rest | Select-Object -First 1) }
        'doctor' { Invoke-LocalDoctor }
        default {
            throw "Unknown local subcommand '$sub'. Use: list, add, build, remove, open, export, doctor."
        }
    }
}
