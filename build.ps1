param(
    [switch]$Clean,
    [string]$VcVars = '',
    [string]$SdkVersion = ''
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = $PSScriptRoot

function Resolve-VcVars64 {
    param([string]$Hint)
    if ($Hint -and (Test-Path -LiteralPath $Hint)) { return $Hint }
    if ($env:WBB_VCVARS64 -and (Test-Path -LiteralPath $env:WBB_VCVARS64)) { return $env:WBB_VCVARS64 }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1
        if ($installPath) {
            $candidate = Join-Path $installPath 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }

    foreach ($drive in @('C:', 'D:', 'E:')) {
        foreach ($rel in @(
            'Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
            'Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat',
            'Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat',
            'Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat',
            'BuildTools\VC\Auxiliary\Build\vcvars64.bat'
        )) {
            $candidate = Join-Path ($drive + '\') $rel
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }
    throw 'Could not locate vcvars64.bat. Install Visual Studio C++ Build Tools or pass -VcVars <path>.'
}

$vcvars = Resolve-VcVars64 -Hint $VcVars
$cmake = (Get-Command cmake.exe).Source
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
$build = Join-Path $root 'build\release-x64'
$dist = Join-Path $root 'dist\WirelessBatteryBar'

# Close only this portable copy. Never force-kill an unrelated running app.
$expectedExe = [IO.Path]::GetFullPath((Join-Path $dist 'WirelessBatteryBar.exe'))
foreach ($running in @(Get-Process -Name WirelessBatteryBar -ErrorAction SilentlyContinue)) {
    if ($running.Path -ne $expectedExe) { continue }
    $mainThread = $running.Threads | Sort-Object StartTime | Select-Object -First 1
    & python (Join-Path $root 'tools\graceful_exit.py') --pid $running.Id --thread $mainThread.Id
    if ($LASTEXITCODE -ne 0) { throw 'Graceful shutdown failed' }
    if (!$running.WaitForExit(10000)) { throw "Process $($running.Id) still holds the executable; exit it first" }
}

# Import the x64 MSVC toolchain into this process so CMake and Ninja inherit it.
$vcvarsCmd = if ($SdkVersion) { '""{0}" {1} >nul && set"' -f $vcvars, $SdkVersion } else { '""{0}" >nul && set"' -f $vcvars }
$environment = & $env:ComSpec /d /s /c $vcvarsCmd
if ($LASTEXITCODE -ne 0) { throw "vcvars64 failed: $LASTEXITCODE" }
foreach ($line in $environment) {
    $separator = $line.IndexOf('=')
    if ($separator -gt 0) {
        [Environment]::SetEnvironmentVariable($line.Substring(0, $separator), $line.Substring($separator + 1), 'Process')
    }
}
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') { throw 'Expected the MSVC x64 toolchain' }
$env:VSLANG = '1033'

& $cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed: $LASTEXITCODE" }
$buildArguments = @('--build', $build, '--parallel', '4')
if ($Clean) { $buildArguments += '--clean-first' }
& $cmake @buildArguments
if ($LASTEXITCODE -ne 0) { throw "Build failed: $LASTEXITCODE" }
& $ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE -ne 0) { throw "Tests failed: $LASTEXITCODE" }

New-Item -ItemType Directory -Force -Path $dist | Out-Null
Copy-Item -LiteralPath (Join-Path $build 'WirelessBatteryBar.exe') -Destination $dist -Force
Get-Item -LiteralPath (Join-Path $dist 'WirelessBatteryBar.exe') | Select-Object FullName,Length
