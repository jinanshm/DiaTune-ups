# update-dll.ps1 - Closes Dia, replaces diatweaks-xaml.dll with diatweaks-xaml-test.dll, and relaunches Dia
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$source = Join-Path $root 'bin\diatweaks-xaml-test.dll'
$dest = Join-Path $root 'bin\diatweaks-xaml.dll'

if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
    throw "Source DLL not found: $source. Build it first before running update-dll.ps1."
}

Write-Host "Stopping Dia to release file lock..."
Get-Process -Name 'diatweaks-watch', 'diatweaks-agent', 'Dia' -ErrorAction SilentlyContinue |
    Stop-Process -Force -ErrorAction SilentlyContinue

Start-Sleep -Milliseconds 600

$stamp = Get-Date -Format 'yyyyMMddHHmmss'
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$updated = $false
while ($sw.Elapsed.TotalSeconds -lt 30) {
    try {
        if (-not (Test-Path -LiteralPath $dest -PathType Leaf)) {
            Move-Item -LiteralPath $source -Destination $dest -Force -ErrorAction Stop
            Write-Host "SUCCESS: Installed $dest."
            $updated = $true
            break
        }
        try {
            $stream = [System.IO.File]::Open($dest, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None)
            $stream.Close()
            Copy-Item -LiteralPath $source -Destination $dest -Force -ErrorAction Stop
            Remove-Item -LiteralPath $source -Force -ErrorAction SilentlyContinue
        } catch {
            $bak = "$dest.old.$stamp"
            Move-Item -LiteralPath $dest -Destination $bak -Force -ErrorAction Stop
            Move-Item -LiteralPath $source -Destination $dest -Force -ErrorAction Stop
            Write-Host "Swapped locked diatweaks-xaml.dll (backup: $(Split-Path -Leaf $bak))."
        }
        Write-Host "SUCCESS: diatweaks-xaml.dll has been updated with the latest build!"
        $updated = $true
        break
    } catch {
        Start-Sleep -Milliseconds 500
    }
}

if (-not $updated) {
    Write-Warning "Could not replace diatweaks-xaml.dll within 30 seconds."
    exit 1
}

Write-Host "Launching Dia with updated tweaks (no console window)..."
$psExe = if (Get-Command 'pwsh' -ErrorAction SilentlyContinue) { 'pwsh' } else { 'powershell.exe' }
& $psExe -NoLogo -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File (Join-Path $root 'cli\diatweaks.ps1') launch
exit $LASTEXITCODE
