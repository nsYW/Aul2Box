<#
.SYNOPSIS
    Install or remove Aul2Box from a built checkout.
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
.PARAMETER MenuOnly
    Only reorder existing Aul2Box and GfxCore menus. Do not install files.
.PARAMETER KeepMenuOrder
    Leave custom order values intact during installation.
.PARAMETER NoBackup
    Skip creating a timestamped backup under <TargetDir>\Backup\ before overwriting.
.EXAMPLE
    .\Tools\install_aul2box.ps1
    .\Tools\install_aul2box.ps1 -Tier Core -TargetDir "C:\Apps\AviUtl2\data"
    .\Tools\install_aul2box.ps1 -MenuOnly
    .\Tools\install_aul2box.ps1 -DevLink
    .\Tools\install_aul2box.ps1 -Uninstall
#>
[CmdletBinding()]
param(
    [string]$TargetDir = "",
    [ValidateSet("Complete", "Core", "Studio", "PerfOpt")]
    [string]$Tier = "Complete",
    [switch]$DevLink,
    [switch]$Uninstall,
    [switch]$MenuOnly,
    [switch]$KeepMenuOrder,
    [switch]$NoBackup
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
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
    [void][IO.Directory]::CreateDirectory($dstDir)
    Copy-Item -LiteralPath $FilePath -Destination $dst -Force
}

function Get-TierPlan {
    param([string]$SelectedTier)

    $allPlugins = @("AudioKit", "ColorIO", "CompKit", "GfxCore", "Mesh3D", "ParticleFX", "PerfOpt", "QuickFX", "SmartFX", "TextVec")
    $allCompanions = @("[GfxCore]", "[PerfOpt]", "[Mesh3D]", "[SmartFX]", "[ParticleFX]", "[CompKit]", "[ColorIO]", "[TextVec]")

    switch ($SelectedTier) {
        "PerfOpt" {
            return @{
                Plugins          = @("PerfOpt")
                ScriptFiles      = @("aul2box.lua", "aul2_sdk.lua")
                ScriptDirs       = @("[PerfOpt]", "aul2_lib")
                LegacyScriptDirs = @()
                LangPacks        = @("PerfOpt")
                CopyCli          = $true
            }
        }
        "Core" {
            return @{
                Plugins          = @("GfxCore")
                ScriptFiles      = @("aul2box.lua", "aul2_sdk.lua", "aul2_path_cloner.lua", "aul2_mask_vector.lua", "aul2_warp_field.lua", "aul2_time_delay.lua", "aul2box_core.mod2", "@Aul2Box_Shader.anm2")
                ScriptDirs       = @("[Aul2Box_Pack]", "[ExEdit_Plus]", "[GfxCore]", "aul2_lib")
                LegacyScriptDirs = @("[Aul2Box_FX]")
                LangPacks        = @("GfxCore", "Aul2Box_Pack", "ExEdit_Plus")
                CopyCli          = $false
            }
        }
        "Studio" {
            return @{
                Plugins          = $allPlugins
                ScriptFiles      = @("aul2box.lua", "aul2_sdk.lua", "aul2_path_cloner.lua", "aul2_mask_vector.lua", "aul2_warp_field.lua", "aul2_time_delay.lua", "aul2box_core.mod2", "@Aul2Box_Shader.anm2", "[Aul2Box_Pack]\@Aul2Box_Audio.anm2")
                ScriptDirs       = $allCompanions + @("aul2_lib")
                LegacyScriptDirs = @()
                LangPacks        = @("GfxCore", "PerfOpt", "Aul2Box_Plugins", "Aul2Box_Pack")
                CopyCli          = $false
            }
        }
        default {
            return @{
                Plugins          = $allPlugins
                ScriptFiles      = @("aul2box.lua", "aul2_sdk.lua", "aul2_path_cloner.lua", "aul2_mask_vector.lua", "aul2_warp_field.lua", "aul2_time_delay.lua", "aul2box_core.mod2", "@Aul2Box_Shader.anm2")
                ScriptDirs       = @("[Aul2Box_Pack]", "[ExEdit_Plus]", "aul2_lib") + $allCompanions
                LegacyScriptDirs = @("[Aul2Box_FX]")
                LangPacks        = @("Aul2Box_Pack", "Aul2Box_Plugins", "GfxCore", "PerfOpt", "ExEdit_Plus")
                CopyCli          = $true
            }
        }
    }
}

$DataDir = Resolve-AviUtl2DataDir -ExplicitDir $TargetDir
$ManifestPath = Join-Path $DataDir $ManifestName
$BackupDir = Join-Path $DataDir ("Backup\Aul2Box_" + (Get-Date -Format "yyyyMMdd_HHmmss_ffff"))
$owned = @{}
$pending = @{}
$links = @{}
$all = Get-TierPlan "Complete"
$groups = @($all.Plugins | ForEach-Object { "Plugin\$_" }) + @($all.ScriptDirs | ForEach-Object { "Script\$_" })
# Deployed paths whose repository source lives outside the matching AviUtl2 root
# (AviUtl2's 8-root layout has no top-level Tools\ folder, so perfopt_cli.py deploys under Plugin\PerfOpt\Tools\).
$RemappedSources = @{
    'Plugin\PerfOpt\Tools\perfopt_cli.py' = 'Tools\perfopt_cli.py'
}

function Resolve-RepoSourceRel([string]$Rel) {
    if ($Rel -match '^Plugin\\GfxCore\\Examples\\([^\\]+)$') { return "Examples\$($Matches[1])" }
    if ($RemappedSources.ContainsKey($Rel)) { return $RemappedSources[$Rel] }
    return $Rel
}

function New-LiteralJunction {
    param(
        [Parameter(Mandatory)][string]$LinkPath,
        [Parameter(Mandatory)][string]$TargetPath
    )
    $parent = Split-Path -Path $LinkPath -Parent
    $leaf   = Split-Path -Path $LinkPath -Leaf
    [void][IO.Directory]::CreateDirectory($parent)
    if ($PSVersionTable.PSVersion.Major -lt 6) {
        # PowerShell 5.1 New-Item -ItemType Junction expands wildcards like [Aul2Box_Pack] in -Path and -Value.
        $escapedParent = [WildcardPattern]::Escape($parent)
        $escapedTarget = [WildcardPattern]::Escape($TargetPath)
        New-Item -ItemType Junction -Path $escapedParent -Name $leaf -Value $escapedTarget -ErrorAction Stop | Out-Null
    } else {
        New-Item -ItemType Junction -Path $LinkPath -Target $TargetPath -ErrorAction Stop | Out-Null
    }
}

# Only relative paths below supported component roots. Never traverse junctions.
function Get-ManagedPath([string]$Rel) {
    $parts = $Rel.Split('\')
    if ($parts.Count -lt 2 -or $parts[0] -notin @("Plugin","Script","Language","Preset") -or
        $Rel -match '[:/]|(^|\\)\.{0,2}(\\|$)|[. ](\\|$)' -or $parts[-1] -in $BaseLangNames) {
        throw "Invalid component path: $Rel"
    }
    if ($parts[0] -eq 'Preset') {
        if ($parts.Count -ne 3 -or $parts[1] -ne "Aul2Box" -or $parts[2] -notlike "*.object") { throw "Unknown preset: $Rel" }
    } elseif ($parts[0] -eq 'Language') {
        if ($parts.Count -ne 2 -or $parts[1] -notmatch '^(.+)\.([^.]+)\.aul2$' -or
            $Matches[1] -notin $LangPrefixes -or $Matches[2] -notin $all.LangPacks) { throw "Unknown language: $Rel" }
    } elseif ("$($parts[0])\$($parts[1])" -notin $groups -and
              !($parts.Count -eq 2 -and $parts[0] -eq "Script" -and $parts[1] -in $all.ScriptFiles)) {
        throw "Unknown component: $Rel"
    }
    $d = $DataDir
    foreach ($part in $parts) {
        if (Test-IsReparsePoint $d) { throw "Refusing to traverse a link: $d" }
        $d = Join-Path $d $part
    }
    return $d
}

function Get-FileDigest([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}

function Test-ManagedEntry($Record) {
    $path = Get-ManagedPath $Record.path
    if (!(Test-Path -LiteralPath $path)) { return $false }
    if ($Record.kind -eq 'link') {
        return ($Record.path -in $groups -and (Test-IsReparsePoint $path) -and
            ([string](Get-Item -LiteralPath $path -Force).Target -eq $Record.target))
    }
    return ($Record.kind -eq 'file' -and !(Test-IsReparsePoint $path) -and
        (Test-Path -LiteralPath $path -PathType Leaf) -and (Get-FileDigest $path) -eq $Record.sha256)
}

function Publish-Manifest {
    $json = [ordered]@{
        schema_version = 2
        entries = @($owned.Values | Sort-Object path)
        updated_at = (Get-Date -Format "o")
    } | ConvertTo-Json -Depth 5
    $tmp = "$ManifestPath.$([guid]::NewGuid()).tmp"
    [IO.File]::WriteAllText($tmp, $json + "`n", (New-Object System.Text.UTF8Encoding($false)))
    if ([IO.File]::Exists($ManifestPath)) { [IO.File]::Replace($tmp, $ManifestPath, "$tmp.previous"); [IO.File]::Delete("$tmp.previous") }
    else { [IO.File]::Move($tmp, $ManifestPath) }
}

function Remove-ManagedEntry($Record) {
    $p = Get-ManagedPath $Record.path
    if (Test-ManagedEntry $Record) {
        if ($Record.kind -eq 'link') { [IO.Directory]::Delete($p, $false) }
        else { [IO.File]::Delete($p) }
        $dir = Split-Path $p -Parent
        while ((Split-Path $dir -Parent) -ne $DataDir -and $dir -ne $DataDir) {
            if (!(Test-Path -LiteralPath $dir) -or (Test-IsReparsePoint $dir) -or
                @(Get-ChildItem -LiteralPath $dir -Force).Count -gt 0) { break }
            [IO.Directory]::Delete($dir, $false)
            $dir = Split-Path $dir -Parent
        }
    } elseif (Test-Path -LiteralPath $p) { Write-Warning "Preserving changed item: $p" }
    $owned.Remove($Record.path)
}

# Reuse each view's own order values. Never renumber the host, third-party
# entries, private labels or hidden scripts. The same IDs drive QuickFX.
function Set-CommonMenuOrder([string[]]$Lines, $Keys) {
    $path = Join-Path $RepoRoot 'NativeSrc\QuickFX\src\menu_order.inc'
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return 0 }
    $sections = [Collections.Generic.Dictionary[string,object]]::new([StringComparer]::Ordinal)
    $entry = $null
    for ($i = 0; $i -lt $Lines.Length; ++$i) {
        $line = $Lines[$i].TrimEnd([char[]]@(13,10))
        if ($line -cmatch '^\uFEFF?\[') {
            $entry = $null
            if ($line -cmatch '^\uFEFF?\[((?:Effect|Movement)\.(.+))\]$' -and $Keys.Contains($Matches[2])) {
                $entry = @{ LabelIndex=-1; OrderIndex=-1; Hidden=$false }
                $sections[$Matches[1]] = $entry
            }
        } elseif ($null -ne $entry) {
            if ($line -cmatch '^order=(\d+)$') { $entry.OrderIndex=$i; $entry.Order=[int]$Matches[1] }
            elseif ($line.StartsWith('label=')) { $entry.LabelIndex=$i; $entry.Label=$line.Substring(6) }
            elseif ($line -ceq 'hide=1') { $entry.Hidden=$true }
        }
    }
    $pools = @{}
    $changed = 0
    $hasPack = $plan.ScriptDirs -contains '[Aul2Box_Pack]'
    foreach ($row in [IO.File]::ReadLines($path)) {
        if (!$row -or $row.StartsWith('//')) { continue }
        if ($row -cmatch '^AUL2_GROUP\((\w+), (\d+), L"([^"]+)"\)$') {
            $pool = $Matches[1]
            $label = $Matches[3].Replace('\\','\')
            $prefix = if ($pool -eq 'tra2') { 'Movement.' } else { 'Effect.' }
            if (!$pools.ContainsKey($pool)) { $pools[$pool] = [Collections.Generic.List[object]]::new() }
            continue
        }
        if ($row -cnotmatch '^AUL2_(?:ITEM|MOVED)\(L"([^"]+)"(?:, L"([^"]+)")?\)$') {
            throw "Invalid menu rule: $row"
        }
        $id = $Matches[1]
        if (!$hasPack -and $id.Contains('@') -and
            !($id.EndsWith('@Aul2Box_Audio') -and $plan.ScriptFiles -contains '[Aul2Box_Pack]\@Aul2Box_Audio.anm2')) { continue }
        $key = $prefix + $id
        if (!$sections.ContainsKey($key)) { continue }
        $entry = $sections[$key]
        if ($entry.Hidden -or $entry.LabelIndex -lt 0 -or $entry.OrderIndex -lt 0) { continue }
        if ($entry.Label -cne $label) {
            if (!$Matches.ContainsKey(2) -or $entry.Label -cne $Matches[2].Replace('\\','\')) { continue }
            $i = $entry.LabelIndex
            $Lines[$i] = $Lines[$i].Replace("label=$($entry.Label)", "label=$label")
            ++$changed
        }
        $pools[$pool].Add($entry)
    }
    foreach ($pool in $pools.Values) {
        if ($pool.Count -lt 2) { continue }
        $slots = @($pool | ForEach-Object { $_.Order } | Sort-Object)
        $last = -1
        $j = 0
        foreach ($entry in $pool) {
            # Older caches can contain ties. Keep the assigned sequence strict.
            $last = [Math]::Max($last + 1, $slots[$j++])
            if ($entry.Order -eq $last) { continue }
            $i = $entry.OrderIndex
            $Lines[$i] = $Lines[$i] -creplace '^order=\d+', "order=$last"
            ++$changed
        }
    }
    return $changed
}

function Update-MenuCache {
    $iniPath = Join-Path $DataDir 'aviutl2.ini'
    if (!(Test-Path -LiteralPath $iniPath -PathType Leaf)) { return }
    if (Test-IsReparsePoint $iniPath) { throw 'Refusing a linked menu cache.' }

    # Use the selected packages' original effect IDs, never translated display
    # names. A third-party item can share a folder or even a plugin prefix.
    $keys = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($pack in $plan.LangPacks) {
        $source = Join-Path $RepoRoot "Language\Default.$pack.aul2"
        foreach ($line in [IO.File]::ReadLines($source)) {
            $eq = $line.IndexOf('=')
            if ($eq -gt 0) { [void]$keys.Add($line.Substring(0,$eq)) }
        }
    }
    $classic = 'Aul2Box\' + (-join [char[]]@(0x5B9A,0x756A,0x52B9,0x679C))
    $lens = 'Aul2Box\' + (-join [char[]]@(0x30EC,0x30F3,0x30BA,0x5909,0x5F62))
    $deform = 'Aul2Box\' + (-join [char[]]@(0x5909,0x5F62))
    # Decode bytes directly to retain the BOM (if present), mixed line endings
    # and the final newline. Invalid UTF-8 must never be silently rewritten.
    $utf8 = [Text.UTF8Encoding]::new($false,$true)
    $original = $utf8.GetString([IO.File]::ReadAllBytes($iniPath))
    $lines = [regex]::Split($original, '(?<=\n)')
    $name = ''
    $moved = 0
    $hidden = 0
    for ($i = 0; !$MenuOnly -and $i -lt $lines.Length; ++$i) {
        $line = $lines[$i].TrimEnd([char[]]@(13,10))
        if ($line -cmatch '^\uFEFF?\[') {
            $name = ''
            if ($line -cmatch '^\uFEFF?\[(?:Effect|Movement)\.(.+)\]$') { $name = $Matches[1] }
            continue
        }
        if (!$name) { continue }
        if ($name.EndsWith('@ExEdit_Plus') -and $keys.Contains($name)) {
            if ($line -ceq 'label=ExEdit_Plus') {
                $lines[$i] = $lines[$i].Replace($line,"label=$classic")
            } elseif ($line -ceq 'hide=0') {
                $lines[$i] = $lines[$i].Replace($line,'hide=1')
                ++$hidden
            }
            continue
        }
        if (!$line.StartsWith('label=')) { continue }
        $label = $line.Substring(6)
        if ($label -ceq $lens -and $name.EndsWith('@Aul2Box_Lens')) {
            $lines[$i] = $lines[$i].Replace($line,"label=$deform")
            ++$moved
            continue
        }
        $engine = $label.Split('\')[0]
        if ($engine -cnotin $plan.Plugins -or $label -ceq 'GfxCore') { continue }
        if ($label -cne $engine -and !$keys.Contains($label)) { continue }
        if ($name -ceq ($engine + '::Dispatch') -or
            ($keys.Contains($name) -and ($name.StartsWith("$engine ") -or $name.StartsWith($engine + '_')))) {
            $lines[$i] = $lines[$i].Replace($line,'label=GfxCore')
            ++$moved
        }
    }
    $ordered = if ($KeepMenuOrder) { 0 } else { Set-CommonMenuOrder $lines $keys }
    $updated = $lines -join ''
    if ([string]::Equals($original,$updated,[StringComparison]::Ordinal)) { return }
    if (Get-Process -Name aviutl2 -ErrorAction SilentlyContinue) {
        Write-Warning 'Close AviUtl2 and rerun with -MenuOnly to update the cached effect menu.'
        return
    }
    $tmp = "$iniPath.$([guid]::NewGuid()).tmp"
    try {
        [IO.File]::WriteAllBytes($tmp,$utf8.GetBytes($updated))
        if ((Test-IsReparsePoint $iniPath) -or
            ![string]::Equals($original,$utf8.GetString([IO.File]::ReadAllBytes($iniPath)),[StringComparison]::Ordinal)) {
            throw 'Menu cache changed during installation.'
        }
        [IO.File]::Replace($tmp,$iniPath,"$tmp.previous")
        [IO.File]::Delete("$tmp.previous")
    } finally { if ([IO.File]::Exists($tmp)) { [IO.File]::Delete($tmp) } }
    Write-Host "[Aul2Box] Updated $moved cached labels and hid $hidden legacy ExEdit entries. Updated $ordered menu fields."
}

if ($MenuOnly) {
    if ($Uninstall -or $DevLink -or $KeepMenuOrder) { throw 'Conflicting menu-only options.' }
    $plan = Get-TierPlan $Tier
    Update-MenuCache
    return
}

if (Test-IsReparsePoint $ManifestPath) { throw 'Refusing a linked manifest.' }
if (Test-Path -LiteralPath $ManifestPath) {
    $manifest = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($manifest.schema_version -eq 2) {
        foreach ($r in $manifest.entries) { $null = Get-ManagedPath $r.path; $owned[$r.path] = $r }
    } elseif ($manifest.schema_version -eq 1) {
        # Legacy manifests claim entire folders. Adopt only proven package files.
        foreach ($rel in $manifest.entries) {
            $p = Get-ManagedPath $rel
            $src = Join-Path $RepoRoot $rel
            if (Test-IsReparsePoint $p) {
                if ($manifest.dev_link -and $rel -in $groups -and [string](Get-Item -LiteralPath $p -Force).Target -eq $src) {
                    $owned[$rel] = [ordered]@{path=$rel; source=$rel; kind='link'; target=$src}
                }
                continue
            }
            $candidates = @($rel)
            if ($rel -in $groups) {
                if (!$rel.StartsWith('Script\') -or !(Test-Path -LiteralPath $src)) { continue }
                $candidates = @(Get-ChildItem -LiteralPath $src -File | ForEach-Object { "$rel\$($_.Name)" })
            }
            foreach ($key in $candidates) {
                $srcRel = Resolve-RepoSourceRel $key
                $file = Join-Path $RepoRoot $srcRel
                if (Test-Path -LiteralPath $file -PathType Leaf) {
                    $r = [ordered]@{path=$key; source=$srcRel; kind='file'; sha256=(Get-FileDigest $file)}
                    if (Test-ManagedEntry $r) { $owned[$key] = $r }
                    else { Write-Warning "Unverified legacy file preserved: $key" }
                }
            }
        }
    } else { throw "Unsupported manifest version." }
} elseif ($Uninstall) {
    Write-Warning 'No ownership manifest. No files removed.'
    foreach ($key in $groups) { if (Test-Path -LiteralPath (Get-ManagedPath $key)) { Write-Host "Review: $key" } }
    exit 0
}

if ($Uninstall) {
    foreach ($r in @($owned.Values)) { Remove-ManagedEntry $r }
    [IO.File]::Delete($ManifestPath)
    Write-Host 'Uninstall complete. Modified and untracked files are preserved.'
    exit 0
}

# Tiers are additive. A later install cannot orphan other tiers or shared dependencies.
$plan = Get-TierPlan $Tier
if ($Tier -eq 'Complete') {
    foreach ($f in Get-ChildItem -LiteralPath (Join-Path $RepoRoot 'Preset\Aul2Box') -File -Filter '*.object') {
        $pending["Preset\Aul2Box\$($f.Name)"] = $f.FullName
    }
    # A development link must never write generated files through Plugin\GfxCore.
    if (!$DevLink) {
        foreach ($f in Get-ChildItem -LiteralPath (Join-Path $RepoRoot 'Examples') -File) {
            if ($f.Extension -eq '.aup2' -or $f.Name -in @('Gallery.html','README.md')) {
                $pending["Plugin\GfxCore\Examples\$($f.Name)"] = $f.FullName
            }
        }
    }
}
foreach ($plugin in $plan.Plugins) {
    $group = "Plugin\$plugin"
    $file = "$group\$plugin.aux2"
    if (!(Test-Path -LiteralPath (Join-Path $RepoRoot $file) -PathType Leaf)) { throw "Build first: $file" }
    if ($DevLink) { $links[$group] = Join-Path $RepoRoot $group }
    else { $pending[$file] = Join-Path $RepoRoot $file }
}
if ($plan.CopyCli -and !$DevLink) {
    $cliRel = 'Plugin\PerfOpt\Tools\perfopt_cli.py'
    $pending[$cliRel] = Join-Path $RepoRoot (Resolve-RepoSourceRel $cliRel)
}
foreach ($name in $plan.ScriptFiles) { $pending["Script\$name"] = Join-Path $RepoRoot "Script\$name" }
foreach ($name in $plan.ScriptDirs) {
    $group = "Script\$name"
    $dir = Join-Path $RepoRoot $group
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw "Missing $dir" }
    if ($DevLink) { $links[$group] = $dir }
    else { foreach ($f in Get-ChildItem -LiteralPath $dir -File) { $pending["$group\$($f.Name)"] = $f.FullName } }
}
foreach ($pref in $LangPrefixes) {
    foreach ($pack in $plan.LangPacks) {
        $rel = "Language\$pref.$pack.aul2"
        $pending[$rel] = Join-Path $RepoRoot $rel
    }
}
foreach ($src in $pending.Values) { if (!(Test-Path -LiteralPath $src -PathType Leaf)) { throw "Missing $src" } }
if (Test-IsReparsePoint (Join-Path $DataDir 'Backup')) { throw 'Refusing a linked backup directory.' }
[void][IO.Directory]::CreateDirectory($DataDir)
$selected = @($plan.Plugins | ForEach-Object { "Plugin\$_" }) + @($plan.ScriptDirs | ForEach-Object { "Script\$_" })
foreach ($group in $selected) {
    $dir = Get-ManagedPath $group
    if (Test-IsReparsePoint $dir) {
        if (!$owned.ContainsKey($group) -or !(Test-ManagedEntry $owned[$group])) { throw "Unmanaged link: $dir" }
    } elseif ($DevLink -and (Test-Path -LiteralPath $dir)) {
        foreach ($f in Get-ChildItem -LiteralPath $dir -Force -Recurse) {
            $rel = $f.FullName.Substring($DataDir.Length + 1)
            if ((Test-IsReparsePoint $f.FullName) -or (!$f.PSIsContainer -and
                (!$owned.ContainsKey($rel) -or !(Test-ManagedEntry $owned[$rel])))) { throw "Cannot replace local content with a link: $rel" }
        }
    }
}
# Checkpoint completed changes even if a later copy fails (e.g. a locked DLL).
try {
    foreach ($group in $selected) {
        $dir = Get-ManagedPath $group
        if ($owned.ContainsKey($group)) { Remove-ManagedEntry $owned[$group] }
        if ($DevLink) {
            foreach ($r in @($owned.Values)) {
                if ($r.path.StartsWith("$group\", [StringComparison]::OrdinalIgnoreCase)) { Remove-ManagedEntry $r }
            }
            if (Test-Path -LiteralPath $dir) { [IO.Directory]::Delete($dir, $false) }
            New-LiteralJunction -LinkPath $dir -TargetPath $links[$group]
            $owned[$group] = [ordered]@{path=$group; source=$group; kind='link'; target=$links[$group]}
        }
    }
    foreach ($rel in $pending.Keys) {
        $dst = Get-ManagedPath $rel
        if (Test-IsReparsePoint $dst) { throw "Unexpected link: $rel" }
        $srcRel = Resolve-RepoSourceRel $rel
        $digest = Get-FileDigest $pending[$rel]
        [void][IO.Directory]::CreateDirectory((Split-Path $dst -Parent))
        if ([IO.File]::Exists($dst)) {
            if ($owned.ContainsKey($rel) -and !(Test-ManagedEntry $owned[$rel])) {
                Write-Warning "Preserving local modification: $rel"
                continue
            }
            # Preserve timestamps and trust records for unchanged managed files.
            if ($owned.ContainsKey($rel) -and $owned[$rel].sha256 -eq $digest) {
                $owned[$rel] = [ordered]@{path=$rel; source=$srcRel; kind='file'; sha256=$digest}
                continue
            }
            if (!$owned.ContainsKey($rel) -and $NoBackup -and (Get-FileDigest $dst) -ne $digest) {
                throw "Unmanaged file requires backup: $rel"
            }
            Backup-ExistingFile $dst $DataDir $BackupDir
        }
        $tmp = "$dst.$([guid]::NewGuid()).tmp"
        try {
            [IO.File]::Copy($pending[$rel], $tmp)
            if ((Get-FileDigest $tmp) -ne $digest) { throw "Copy verification failed: $rel" }
            if ([IO.File]::Exists($dst)) { [IO.File]::Replace($tmp, $dst, "$tmp.previous"); [IO.File]::Delete("$tmp.previous") }
            else { [IO.File]::Move($tmp, $dst) }
        } finally { if ([IO.File]::Exists($tmp)) { [IO.File]::Delete($tmp) } }
        $owned[$rel] = [ordered]@{path=$rel; source=$srcRel; kind='file'; sha256=$digest}
    }
} finally { Publish-Manifest }
foreach ($name in $plan.LegacyScriptDirs) {
    if (Test-Path -LiteralPath (Join-Path $DataDir "Script\$name")) { Write-Warning "Review obsolete scripts manually: $name" }
}

Update-MenuCache

Write-Host "Installation complete. Tracking $($owned.Count) entries in $DataDir."
