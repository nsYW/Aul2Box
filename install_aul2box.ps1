<#
.SYNOPSIS
    1-Click End-User Installer, Uninstaller & Developer Junction Deployer for Aul2Box (AviUtl2).
.DESCRIPTION
    Auto-detects AviUtl2's application data directory (C:\ProgramData\aviutl2 or a portable
    `data\` folder via -TargetDir), safely backs up existing Aul2Box files without touching
    third-party plugins or AviUtl2's base language files (Default.aul2, English.aul2,
    Simplified Chinese, Korean), and deploys Plugin/, Script/, and Language/ assets.

    All filesystem operations use -LiteralPath so AviUtl2 bracketed folders such as
    [Aul2Box_Pack] and [ExEdit_Plus] are handled cleanly without PowerShell
    wildcard expansion issues. Upgrading Complete/Core installs also safely back up
    and remove obsolete pre-consolidation Script folders without touching third-party assets.
.PARAMETER TargetDir
    Path to the AviUtl2 data folder (e.g. C:\ProgramData\aviutl2 or <AviUtl2>\data).
    If a directory containing aviutl2.exe is passed, its `data\` subfolder is used automatically.
.PARAMETER Tier
    Installation tier: Complete (default), Core, Studio, or PerfOpt.
.PARAMETER DevLink
    Developer mode: creates NTFS directory junctions for Script/ and Plugin/ subfolders
    instead of copying, enabling instant live-reload edits from your Git clone.
.PARAMETER Uninstall
    Cleanly removes ONLY Aul2Box-installed files and junctions recorded in the install
    manifest (never removes third-party plugins or base AviUtl2 language files).
.PARAMETER NoBackup
    Skip creating a timestamped backup under <TargetDir>\Backup\ before overwriting.
.EXAMPLE
    .\install_aul2box.ps1
    .\install_aul2box.ps1 -Tier Core -TargetDir "C:\Apps\AviUtl2\data"
    .\install_aul2box.ps1 -DevLink
    .\install_aul2box.ps1 -Uninstall
#>
[CmdletBinding()]
param(
    [string]$TargetDir = "",
    [ValidateSet("Complete", "Core", "Studio", "PerfOpt")]
    [string]$Tier = "Complete",
    [switch]$DevLink,
    [switch]$Uninstall,
    [switch]$NoBackup
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = $PSScriptRoot
$ManifestName = "aul2box_install_manifest.json"
# Build CJK language prefixes from Unicode code points so UTF-8 no-BOM works identically in PowerShell 5.1 & 7+
$LangZhCN = (-join ([char[]]@(0x7B80, 0x4F53, 0x4E2D, 0x6587)))
$LangKoKR = (-join ([char[]]@(0xD55C, 0xAD6D, 0xC5B4)))
$LangPrefixes = @("Default", "English", $LangZhCN, $LangKoKR)
$BaseLangNames = @("Default.aul2", "English.aul2", "$LangZhCN.aul2", "$LangKoKR.aul2")

function Resolve-AviUtl2DataDir {
    param([string]$ExplicitDir)

    if ($ExplicitDir) {
        $resolved = [System.IO.Path]::GetFullPath($ExplicitDir.Trim()).TrimEnd('\', '/')
        if (Test-Path -LiteralPath (Join-Path $resolved "aviutl2.exe")) {
            $portableData = Join-Path $resolved "data"
            Write-Host "[Aul2Box] Detected AviUtl2 executable directory -> using portable data folder: $portableData"
            return $portableData
        }
        return $resolved
    }

    if ($env:AVIUTL2_DIR) {
        $envData = Join-Path $env:AVIUTL2_DIR "data"
        if (Test-Path -LiteralPath $envData) {
            Write-Host "[Aul2Box] Auto-detected portable data folder from AVIUTL2_DIR: $envData"
            return $envData
        }
    }

    $progData = Join-Path $env:ProgramData "aviutl2"
    Write-Host "[Aul2Box] Using standard AviUtl2 ProgramData directory: $progData"
    return $progData
}

function Test-IsReparsePoint {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    $item = Get-Item -LiteralPath $Path -Force
    return (($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0)
}

function Remove-SafePath {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return }
    if (Test-IsReparsePoint -Path $Path) {
        # Remove junction/symlink cleanly WITHOUT deleting target repository contents!
        $item = Get-Item -LiteralPath $Path -Force
        if ($item.PSIsContainer) {
            [System.IO.Directory]::Delete($Path, $false)
        } else {
            [System.IO.File]::Delete($Path)
        }
    } else {
        Remove-Item -LiteralPath $Path -Recurse -Force
    }
}

function Backup-ExistingFile {
    param(
        [string]$FilePath,
        [string]$DataRoot,
        [string]$BackupRoot
    )
    if ($NoBackup -or -not (Test-Path -LiteralPath $FilePath)) { return }
    if (Test-IsReparsePoint -Path $FilePath) { return }
    $rel = $FilePath.Substring($DataRoot.Length).TrimStart('\', '/')
    $dst = Join-Path $BackupRoot $rel
    $dstDir = Split-Path -Parent $dst
    if (-not (Test-Path -LiteralPath $dstDir)) {
        New-Item -ItemType Directory -Path $dstDir -Force | Out-Null
    }
    Copy-Item -LiteralPath $FilePath -Destination $dst -Force
}

function Get-TierPlan {
    param([string]$SelectedTier)

    $allPlugins = @("AudioKit", "ColorIO", "CompKit", "GfxCore", "Mesh3D", "ParticleFX", "PerfOpt", "SmartFX", "TextVec")
    $allCompanions = @("[PerfOpt]", "[Mesh3D]", "[SmartFX]", "[ParticleFX]", "[CompKit]", "[ColorIO]", "[TextVec]")

    switch ($SelectedTier) {
        "PerfOpt" {
            return @{
                Plugins          = @("PerfOpt")
                ScriptFiles      = @("aul2box.lua")
                ScriptDirs       = @("[PerfOpt]")
                LegacyScriptDirs = @()
                LangPacks        = @("PerfOpt")
                CopyCli          = $true
            }
        }
        "Core" {
            return @{
                Plugins          = @("GfxCore")
                ScriptFiles      = @("aul2box.lua", "aul2box_core.mod2", "@Aul2Box_Shader.anm2")
                ScriptDirs       = @("[Aul2Box_Pack]", "[ExEdit_Plus]")
                LegacyScriptDirs = @("[Aul2Box_FX]")
                LangPacks        = @("GfxCore", "Aul2Box_Pack", "ExEdit_Plus")
                CopyCli          = $false
            }
        }
        "Studio" {
            return @{
                Plugins          = $allPlugins
                ScriptFiles      = @("aul2box.lua", "aul2box_core.mod2", "@Aul2Box_Shader.anm2")
                ScriptDirs       = $allCompanions
                LegacyScriptDirs = @()
                LangPacks        = @("GfxCore", "PerfOpt", "Aul2Box_Plugins")
                CopyCli          = $false
            }
        }
        default {
            return @{
                Plugins          = $allPlugins
                ScriptFiles      = @("aul2box.lua", "aul2box_core.mod2", "@Aul2Box_Shader.anm2")
                ScriptDirs       = @("[Aul2Box_Pack]", "[ExEdit_Plus]") + $allCompanions
                LegacyScriptDirs = @("[Aul2Box_FX]")
                LangPacks        = @("Aul2Box_Pack", "Aul2Box_Plugins", "GfxCore", "PerfOpt", "ExEdit_Plus")
                CopyCli          = $true
            }
        }
    }
}

$DataDir = Resolve-AviUtl2DataDir -ExplicitDir $TargetDir
$ManifestPath = Join-Path $DataDir $ManifestName

if ($Uninstall) {
    Write-Host "[Aul2Box] Uninstalling Aul2Box from: $DataDir"
    $removed = 0
    if (Test-Path -LiteralPath $ManifestPath) {
        $manifest = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
        foreach ($rel in $manifest.entries) {
            $leaf = Split-Path -Leaf $rel
            if ($BaseLangNames -contains $leaf) { continue }
            $full = Join-Path $DataDir $rel
            if (Test-Path -LiteralPath $full) {
                Remove-SafePath -Path $full
                $removed++
            }
        }
        Remove-Item -LiteralPath $ManifestPath -Force
        Write-Host "[Aul2Box] Removed $removed Aul2Box-managed entry/entries via install manifest."
    } else {
        Write-Host "[Aul2Box] No install manifest found; removing known Aul2Box directories/files safely..."
        $plan = Get-TierPlan -SelectedTier "Complete"
        foreach ($p in $plan.Plugins) {
            $d = Join-Path $DataDir "Plugin\$p"
            if (Test-Path -LiteralPath $d) { Remove-SafePath -Path $d; $removed++ }
        }
        foreach ($sf in $plan.ScriptFiles) {
            $f = Join-Path $DataDir "Script\$sf"
            if (Test-Path -LiteralPath $f) { Remove-SafePath -Path $f; $removed++ }
        }
        foreach ($sd in ($plan.ScriptDirs + $plan.LegacyScriptDirs)) {
            $d = Join-Path $DataDir "Script\$sd"
            if (Test-Path -LiteralPath $d) { Remove-SafePath -Path $d; $removed++ }
        }
        foreach ($pref in $LangPrefixes) {
            foreach ($pack in $plan.LangPacks) {
                $lf = Join-Path $DataDir "Language\$pref.$pack.aul2"
                if (Test-Path -LiteralPath $lf) { Remove-SafePath -Path $lf; $removed++ }
            }
        }
        Write-Host "[Aul2Box] Removed $removed known Aul2Box item(s). Third-party plugins & base .aul2 untouched."
    }
    Write-Host "[Aul2Box] Uninstall complete. Restart AviUtl2 if it is currently running."
    exit 0
}

# Validate source repo layout
if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot "Script\aul2box.lua"))) {
    throw "Repository Script\aul2box.lua not found under '$RepoRoot'."
}

$plan = Get-TierPlan -SelectedTier $Tier
$timestamp = Get-Date -Format "yyyyMMdd_HHmmss"
$BackupDir = Join-Path $DataDir "Backup\Aul2Box_$timestamp"

foreach ($sub in @("Plugin", "Script", "Language")) {
    $d = Join-Path $DataDir $sub
    if (-not (Test-Path -LiteralPath $d)) {
        New-Item -ItemType Directory -Path $d -Force | Out-Null
    }
}

$installedEntries = New-Object System.Collections.Generic.List[string]
$missingBinaries = New-Object System.Collections.Generic.List[string]

Write-Host "[Aul2Box] Installing tier '$Tier' ($(if ($DevLink) { 'DevLink Junction Mode' } else { 'Copy Mode' })) -> $DataDir"

# 1. Plugins (Plugin/<Name>/<Name>.aux2)
foreach ($p in $plan.Plugins) {
    $srcDir = Join-Path $RepoRoot "Plugin\$p"
    $srcAux = Join-Path $srcDir "$p.aux2"
    if (-not (Test-Path -LiteralPath $srcAux)) {
        $missingBinaries.Add("Plugin\$p\$p.aux2")
        continue
    }
    $dstDir = Join-Path $DataDir "Plugin\$p"
    if ($DevLink) {
        if (Test-Path -LiteralPath $dstDir) {
            if (-not (Test-IsReparsePoint -Path $dstDir)) {
                Backup-ExistingFile -FilePath (Join-Path $dstDir "$p.aux2") -DataRoot $DataDir -BackupRoot $BackupDir
            }
            Remove-SafePath -Path $dstDir
        }
        $null = cmd /c "mklink /J `"$dstDir`" `"$srcDir`""
        if ($LASTEXITCODE -ne 0) { throw "Failed to create NTFS junction: $dstDir -> $srcDir" }
        $installedEntries.Add("Plugin\$p")
    } else {
        if (-not (Test-Path -LiteralPath $dstDir)) {
            New-Item -ItemType Directory -Path $dstDir -Force | Out-Null
        }
        $dstAux = Join-Path $dstDir "$p.aux2"
        Backup-ExistingFile -FilePath $dstAux -DataRoot $DataDir -BackupRoot $BackupDir
        Copy-Item -LiteralPath $srcAux -Destination $dstAux -Force
        $installedEntries.Add("Plugin\$p\$p.aux2")
        $installedEntries.Add("Plugin\$p")
    }
}

# Optional perfopt_cli.py inside Plugin\PerfOpt\Tools\
if ($plan.CopyCli -and -not $DevLink) {
    $srcCli = Join-Path $RepoRoot "Tools\perfopt_cli.py"
    if (Test-Path -LiteralPath $srcCli) {
        $dstTools = Join-Path $DataDir "Plugin\PerfOpt\Tools"
        if (-not (Test-Path -LiteralPath $dstTools)) {
            New-Item -ItemType Directory -Path $dstTools -Force | Out-Null
        }
        $dstCli = Join-Path $dstTools "perfopt_cli.py"
        Copy-Item -LiteralPath $srcCli -Destination $dstCli -Force
        $installedEntries.Add("Plugin\PerfOpt\Tools\perfopt_cli.py")
    }
}

# 2. Root Script files (aul2box.lua, aul2box_core.mod2, @Aul2Box_Shader.anm2)
foreach ($sf in $plan.ScriptFiles) {
    $srcFile = Join-Path $RepoRoot "Script\$sf"
    if (-not (Test-Path -LiteralPath $srcFile)) {
        if ($sf.EndsWith(".mod2")) {
            $missingBinaries.Add("Script\$sf")
            continue
        }
        throw "Required script file missing: $srcFile"
    }
    $dstFile = Join-Path $DataDir "Script\$sf"
    Backup-ExistingFile -FilePath $dstFile -DataRoot $DataDir -BackupRoot $BackupDir
    if (Test-IsReparsePoint -Path $dstFile) { Remove-SafePath -Path $dstFile }
    Copy-Item -LiteralPath $srcFile -Destination $dstFile -Force
    $installedEntries.Add("Script\$sf")
}

# 3. Script subfolders ([Aul2Box_Pack], [ExEdit_Plus], plugin companions)
foreach ($sd in $plan.ScriptDirs) {
    $srcSub = Join-Path $RepoRoot "Script\$sd"
    if (-not (Test-Path -LiteralPath $srcSub)) {
        throw "Required script folder missing: $srcSub"
    }
    $dstSub = Join-Path $DataDir "Script\$sd"
    if ($DevLink) {
        if (Test-Path -LiteralPath $dstSub) {
            if (-not (Test-IsReparsePoint -Path $dstSub)) {
                foreach ($f in (Get-ChildItem -LiteralPath $dstSub -File)) {
                    Backup-ExistingFile -FilePath $f.FullName -DataRoot $DataDir -BackupRoot $BackupDir
                }
            }
            Remove-SafePath -Path $dstSub
        }
        $null = cmd /c "mklink /J `"$dstSub`" `"$srcSub`""
        if ($LASTEXITCODE -ne 0) { throw "Failed to create NTFS junction: $dstSub -> $srcSub" }
        $installedEntries.Add("Script\$sd")
    } else {
        if (Test-IsReparsePoint -Path $dstSub) { Remove-SafePath -Path $dstSub }
        if (-not (Test-Path -LiteralPath $dstSub)) {
            New-Item -ItemType Directory -Path $dstSub -Force | Out-Null
        }
        foreach ($f in (Get-ChildItem -LiteralPath $srcSub -File)) {
            $dstF = Join-Path $dstSub $f.Name
            Backup-ExistingFile -FilePath $dstF -DataRoot $DataDir -BackupRoot $BackupDir
            Copy-Item -LiteralPath $f.FullName -Destination $dstF -Force
        }
        $installedEntries.Add("Script\$sd")
    }
}

# 3b. Safe legacy-upgrade cleanup (Complete / Core):
#     If obsolete pre-consolidation Script\[Aul2Box_FX] exists from an earlier install,
#     back up any regular files (unless -NoBackup) and remove it via -LiteralPath so
#     AviUtl2 does not display stale duplicate menu entries. Never touches third-party assets.
foreach ($lsd in $plan.LegacyScriptDirs) {
    $legacyDir = Join-Path $DataDir "Script\$lsd"
    if (Test-Path -LiteralPath $legacyDir) {
        if (-not (Test-IsReparsePoint -Path $legacyDir)) {
            foreach ($lf in @(Get-ChildItem -LiteralPath $legacyDir -File -Recurse)) {
                if ($null -ne $lf) {
                    Backup-ExistingFile -FilePath $lf.FullName -DataRoot $DataDir -BackupRoot $BackupDir
                }
            }
        }
        Remove-SafePath -Path $legacyDir
        Write-Host "[Aul2Box] Cleaned up obsolete pre-consolidation folder (merged into [Aul2Box_Pack]): Script\$lsd"
    }
}

# 4. Differential 4-language .aul2 packs (NEVER touches base Default/English/zh-CN/ko .aul2!)
foreach ($pref in $LangPrefixes) {
    foreach ($pack in $plan.LangPacks) {
        $fname = "$pref.$pack.aul2"
        if ($BaseLangNames -contains $fname) { continue }
        $srcLang = Join-Path $RepoRoot "Language\$fname"
        if (-not (Test-Path -LiteralPath $srcLang)) {
            throw "Required language pack missing: $srcLang"
        }
        $dstLang = Join-Path $DataDir "Language\$fname"
        Backup-ExistingFile -FilePath $dstLang -DataRoot $DataDir -BackupRoot $BackupDir
        Copy-Item -LiteralPath $srcLang -Destination $dstLang -Force
        $installedEntries.Add("Language\$fname")
    }
}

# 5. Migrate stale cached menu label (Aul2Box\LensDeform -> Aul2Box\Deform) in aviutl2.ini when AviUtl2 is closed
$iniPath = Join-Path $DataDir "aviutl2.ini"
if (Test-Path -LiteralPath $iniPath) {
    $oldLbl = "label=Aul2Box\" + (-join [char[]]@(0x30EC,0x30F3,0x30BA,0x5909,0x5F62))
    $newLbl = "label=Aul2Box\" + (-join [char[]]@(0x5909,0x5F62))
    $iniRaw = [System.IO.File]::ReadAllText($iniPath, (New-Object System.Text.UTF8Encoding($false)))
    if ($iniRaw.Contains($oldLbl)) {
        $running = Get-Process -Name "aviutl2" -ErrorAction SilentlyContinue
        if ($running) {
            Write-Warning "AviUtl2 is currently running; close AviUtl2 and re-run install_aul2box.ps1 to merge cached legacy lens-deform labels into Deform in aviutl2.ini."
        } else {
            $iniNew = $iniRaw.Replace($oldLbl, $newLbl)
            [System.IO.File]::WriteAllText($iniPath, $iniNew, (New-Object System.Text.UTF8Encoding($false)))
            Write-Host "[Aul2Box] Migrated cached legacy deform labels in aviutl2.ini."
        }
    }
}

# Write manifest for clean -Uninstall
$manifestObj = [ordered]@{
    schema_version = 1
    tier           = $Tier
    dev_link       = [bool]$DevLink
    installed_at   = (Get-Date -Format "o")
    entries        = ($installedEntries | Select-Object -Unique)
}
$manifestJson = $manifestObj | ConvertTo-Json -Depth 4
[System.IO.File]::WriteAllText($ManifestPath, $manifestJson + "`n", (New-Object System.Text.UTF8Encoding($false)))

if ($missingBinaries.Count -gt 0) {
    Write-Warning "Some native binaries were not present in the repo checkout (run .\build_all.bat first or download a release .au2pkg.zip):"
    foreach ($mb in $missingBinaries) {
        Write-Warning "  - Missing: $mb"
    }
}

Write-Host "[Aul2Box] Installation complete! Installed $($installedEntries.Count) item(s) to: $DataDir"
if (Test-Path -LiteralPath $BackupDir) {
    Write-Host "[Aul2Box] Previous Aul2Box files backed up to: $BackupDir"
}
Write-Host "[Aul2Box] Restart AviUtl2 to load the updated plugins, scripts, and language packs."
exit 0
