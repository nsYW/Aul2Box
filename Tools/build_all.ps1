<#
.SYNOPSIS
    Build Aul2Box with CMake and Ninja or MSBuild.
.DESCRIPTION
    Discovers the Windows x64 build tools and compiles the shaders and native modules.
    Relative build directories are resolved from the repository root.
.EXAMPLE
    .\Tools\build_all.ps1
    .\Tools\build_all.ps1 -NoStageOutputs -RunTests
    .\Tools\build_all.ps1 -Target TextVec -UpdateInTreeDxbc
#>
[CmdletBinding()]
param(
    [string]$BuildDir = "build_cmake",
    [ValidateSet("Release", "RelWithDebInfo", "Debug")]
    [string]$Config = "Release",
    [ValidateSet("Auto", "Ninja", "VisualStudio")]
    [string]$Generator = "Auto",
    [switch]$NoStageOutputs,
    [switch]$UpdateInTreeDxbc,
    [switch]$NoTests,
    [switch]$RunTests,
    [string]$Target = "",
    [string]$SdkDir = "",
    [string]$CompilerLauncher = "",
    [switch]$Clean
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
if ([System.IO.Path]::IsPathRooted($BuildDir)) {
    $BuildPath = $BuildDir
} else {
    $BuildPath = Join-Path $RepoRoot $BuildDir
}

function Find-VisualStudioInstallation {
    $vswhereCandidates = @(
        (Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"),
        (Join-Path $env:ProgramFiles "Microsoft Visual Studio\Installer\vswhere.exe")
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_) }

    foreach ($vswhere in $vswhereCandidates) {
        $vsPath = & $vswhere -latest -prerelease -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath 2>$null
        if ($vsPath) {
            $first = ($vsPath | Select-Object -First 1).Trim()
            if ($first -and (Test-Path -LiteralPath $first)) {
                return $first
            }
        }
    }
    return $null
}

function Import-VcVars64Environment {
    param([Parameter(Mandatory = $true)][string]$VsInstallPath)
    $vcvars = Join-Path $VsInstallPath "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path -LiteralPath $vcvars)) {
        throw "vcvars64.bat not found at '$vcvars'. Install the C++ x64 build tools workload."
    }
    Write-Host "[Aul2Box] Loading MSVC x64 environment from: $VsInstallPath"
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = "cmd.exe"
    $psi.Arguments = "/d /s /c `"`"$vcvars`" >nul && set`""
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $proc = [System.Diagnostics.Process]::Start($psi)
    $stdout = $proc.StandardOutput.ReadToEnd()
    $stderr = $proc.StandardError.ReadToEnd()
    $proc.WaitForExit()
    if ($proc.ExitCode -ne 0) {
        throw "vcvars64.bat failed with exit code $($proc.ExitCode): $stderr"
    }
    foreach ($line in ($stdout -split "`r?`n")) {
        $eq = $line.IndexOf('=')
        if ($eq -gt 0) {
            $name = $line.Substring(0, $eq)
            $val  = $line.Substring($eq + 1)
            [System.Environment]::SetEnvironmentVariable($name, $val, "Process")
        }
    }
}

function Resolve-ToolPath {
    param(
        [Parameter(Mandatory = $true)][string]$ExeName,
        [string[]]$ExtraCandidates = @()
    )
    $cmd = Get-Command $ExeName -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($cand in $ExtraCandidates) {
        if ($cand -and (Test-Path -LiteralPath $cand)) { return $cand }
    }
    return $null
}

# 1. Discover Visual Studio & load x64 MSVC environment if cl.exe is not already active
$vsPath = Find-VisualStudioInstallation
$clExisting = Get-Command "cl.exe" -ErrorAction SilentlyContinue
if (-not $clExisting) {
    if (-not $vsPath) {
        throw "Visual Studio 2022/2026 or Visual Studio Build Tools with C++ x64 workload not found via vswhere.exe."
    }
    Import-VcVars64Environment -VsInstallPath $vsPath
} else {
    Write-Host "[Aul2Box] Using active MSVC compiler: $($clExisting.Source)"
}

# 2. Locate CMake, CTest, and Ninja (checking PATH first, then Visual Studio bundled extensions)
$vsCmakeDir = if ($vsPath) { Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake" } else { "" }
$cmakeExe = Resolve-ToolPath "cmake.exe" @(
    $(if ($vsCmakeDir) { Join-Path $vsCmakeDir "CMake\bin\cmake.exe" }),
    (Join-Path $env:ProgramFiles "CMake\bin\cmake.exe")
)
if (-not $cmakeExe) {
    throw "cmake.exe not found in PATH or Visual Studio CMake tools. Install CMake >= 3.22."
}
$ctestExe = Join-Path (Split-Path -Parent $cmakeExe) "ctest.exe"

$ninjaExe = Resolve-ToolPath "ninja.exe" @(
    $(if ($vsCmakeDir) { Join-Path $vsCmakeDir "Ninja\ninja.exe" })
)

# Choose generator
$selectedGen = $Generator
if ($selectedGen -eq "Auto") {
    if ($ninjaExe) { $selectedGen = "Ninja" } else { $selectedGen = "VisualStudio" }
}
if ($selectedGen -eq "Ninja" -and -not $ninjaExe) {
    throw "Generator 'Ninja' requested, but ninja.exe was not found."
}

Write-Host "[Aul2Box] CMake     : $cmakeExe"
Write-Host "[Aul2Box] Generator : $selectedGen"
if ($ninjaExe -and $selectedGen -eq "Ninja") {
    Write-Host "[Aul2Box] Ninja     : $ninjaExe"
}
Write-Host "[Aul2Box] BuildDir  : $BuildPath"

if ($Clean -and (Test-Path -LiteralPath $BuildPath)) {
    Write-Host "[Aul2Box] Cleaning build directory: $BuildPath"
    Remove-Item -LiteralPath $BuildPath -Recurse -Force
}

# 3. Configure CMake
$stageFlag  = if ($NoStageOutputs) { "OFF" } else { "ON" }
$dxbcFlag   = if ($UpdateInTreeDxbc) { "ON" } else { "OFF" }
$testsFlag  = if ($NoTests) { "OFF" } else { "ON" }

$configArgs = @(
    "-S", $RepoRoot,
    "-B", $BuildPath,
    "-DAUL2_STAGE_OUTPUTS=$stageFlag",
    "-DAUL2_UPDATE_IN_TREE_DXBC=$dxbcFlag",
    "-DAUL2_BUILD_TESTS=$testsFlag"
)
if ($SdkDir) {
    $configArgs += "-DAVIUTL2_SDK_DIR=$SdkDir"
}

$effectiveLauncher = if ($CompilerLauncher) {
    $CompilerLauncher
} elseif ($env:CMAKE_CXX_COMPILER_LAUNCHER) {
    $env:CMAKE_CXX_COMPILER_LAUNCHER
} else {
    ""
}
if ($effectiveLauncher) {
    Write-Host "[Aul2Box] Launcher  : $effectiveLauncher"
    $configArgs += "-DCMAKE_CXX_COMPILER_LAUNCHER=$effectiveLauncher"
}

if ($selectedGen -eq "Ninja") {
    $configArgs += @(
        "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$ninjaExe",
        "-DCMAKE_BUILD_TYPE=$Config",
        "-DCMAKE_CXX_COMPILER=cl.exe"
    )
} else {
    $configArgs += @("-A", "x64")
}

Write-Host "[Aul2Box] Configuring..."
& $cmakeExe @configArgs
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

# 4. Build (parallel across all logical cores)
$buildArgs = @("--build", $BuildPath, "--parallel")
if ($selectedGen -ne "Ninja") {
    $buildArgs += @("--config", $Config)
}
if ($Target) {
    $buildArgs += @("--target", $Target)
}

Write-Host "[Aul2Box] Building..."
& $cmakeExe @buildArgs
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

# 5. Optional CTest execution
if ($RunTests) {
    if ($NoTests) {
        Write-Warning "-RunTests ignored because -NoTests was specified."
    } elseif (-not (Test-Path -LiteralPath $ctestExe)) {
        throw "ctest.exe not found next to cmake.exe ($ctestExe)."
    } else {
        Write-Host "[Aul2Box] Running CTest suite..."
        $ctestJobs = [Math]::Max(1, [Math]::Min(4, [Environment]::ProcessorCount))
        $ctestArgs = @("--test-dir", $BuildPath, "--output-on-failure", "--parallel", "$ctestJobs")
        if ($selectedGen -ne "Ninja") {
            $ctestArgs += @("-C", $Config)
        }
        & $ctestExe @ctestArgs
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
}

Write-Host "[Aul2Box] Build completed successfully."
exit 0
