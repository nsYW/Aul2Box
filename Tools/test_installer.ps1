# Run after staging the ten binaries. All targets are brand new scratch directories.
$ErrorActionPreference = 'Stop'
$RepoRoot = Split-Path -Parent $PSScriptRoot
$installer = Join-Path $PSScriptRoot 'install_aul2box.ps1'

function Remove-ScratchDir([string]$Path) {
    if (!(Test-Path -LiteralPath $Path)) { return }
    # Unlink any leftover junctions safely before recursive removal.
    foreach ($item in Get-ChildItem -LiteralPath $Path -Recurse -Force -ErrorAction SilentlyContinue) {
        if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
            [IO.Directory]::Delete($item.FullName, $false)
        }
    }
    Remove-Item -LiteralPath $Path -Recurse -Force -ErrorAction SilentlyContinue
}

function Assert-ManifestSources([string]$RootDir) {
    $manifestPath = Join-Path $RootDir 'aul2box_install_manifest.json'
    if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw "Missing manifest: $manifestPath"
    }
    $m = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($m.schema_version -ne 2) { throw "Unexpected schema_version: $($m.schema_version)" }
    foreach ($e in $m.entries) {
        if (!$e.source) { throw "Manifest entry missing source field: $($e.path)" }
        $srcPath = Join-Path $RepoRoot $e.source
        if ($e.kind -eq 'file') {
            if (!(Test-Path -LiteralPath $srcPath -PathType Leaf)) {
                throw "Manifest source does not exist: $($e.path) -> $($e.source)"
            }
            $dstPath = Join-Path $RootDir $e.path
            if (!(Test-Path -LiteralPath $dstPath -PathType Leaf)) {
                throw "Deployed file missing: $($e.path)"
            }
            $srcHash = (Get-FileHash -LiteralPath $srcPath -Algorithm SHA256).Hash
            $dstHash = (Get-FileHash -LiteralPath $dstPath -Algorithm SHA256).Hash
            if ($e.sha256 -ne $srcHash -or $dstHash -ne $e.sha256) {
                throw "SHA-256 mismatch for $($e.path) (source=$($e.source))"
            }
        } elseif ($e.kind -eq 'link') {
            if (!(Test-Path -LiteralPath $srcPath -PathType Container)) {
                throw "Manifest link source missing: $($e.path) -> $($e.source)"
            }
        }
    }
    return $m
}

$tiers = 'Core','PerfOpt','Studio','Complete'
foreach ($a in $tiers) {
    foreach ($b in $tiers) {
        $root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-install-" + [guid]::NewGuid())
        try {
            & $installer -TargetDir $root -NoBackup -Tier $a
            if ($a -in 'Studio','Complete') {
                foreach ($item in 'Script\[GfxCore]\GfxCore_Render.anm2','Script\[Aul2Box_Pack]\@Aul2Box_Audio.anm2','Language\English.Aul2Box_Pack.aul2') {
                    if (!(Test-Path -LiteralPath (Join-Path $root $item))) { throw "Missing $a panel file $item" }
                }
            }
            $file = Join-Path $root 'Script\aul2box.lua'
            $extra = Join-Path $root 'Script\local.txt'
            $sub = Get-ChildItem -LiteralPath "$root\Plugin" -Directory | Select-Object -First 1
            $inside = Join-Path $sub.FullName 'user.txt'
            foreach ($path in $file,$extra,$inside) { [IO.File]::WriteAllText($path, 'local') }
            & $installer -TargetDir $root -NoBackup -Tier $b
            & $installer -TargetDir $root -Uninstall
            & $installer -TargetDir $root -Uninstall
            foreach ($path in $file,$extra,$inside) {
                if ([IO.File]::ReadAllText($path) -ne 'local') { throw "File changed: $path" }
            }
            if (@(Get-ChildItem -LiteralPath $root -Recurse -File | Where-Object { !$_.FullName.StartsWith("$root\Backup\") }).Count -ne 3) {
                throw "Unexpected files after $a -> $b"
            }
        } finally {
            Remove-ScratchDir $root
        }
    }
}

# Verify DevLink transitions across bracketed Script folders (Core) and remapped CLI folder (PerfOpt).
foreach ($linkTier in 'Core','PerfOpt') {
    $root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-links-" + [guid]::NewGuid())
    try {
        foreach ($mode in $false,$true,$false,$true) {
            & $installer -TargetDir $root -NoBackup -Tier $linkTier -DevLink:$mode
        }
        & $installer -TargetDir $root -Uninstall
        if (Test-Path -LiteralPath "$root\Plugin\GfxCore") { throw "Junction remains: GfxCore" }
        if (Test-Path -LiteralPath "$root\Plugin\PerfOpt") { throw "Junction remains: PerfOpt" }
        if (@(Get-ChildItem -LiteralPath $root -File -Recurse -ErrorAction SilentlyContinue).Count -ne 0) {
            throw "Files remain after DevLink uninstall ($linkTier)"
        }
    } finally {
        Remove-ScratchDir $root
    }
}
Write-Host 'PASS 16 tier pairs, 8 link transitions (Core + PerfOpt) and user content retention'

# Verify every manifest entry resolves to a real repo source with matching SHA-256,
# including Plugin\PerfOpt\Tools\perfopt_cli.py -> Tools\perfopt_cli.py, and legacy v1 adoption.
foreach ($checkTier in 'PerfOpt','Complete') {
    $root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-manifest-" + [guid]::NewGuid())
    try {
        & $installer -TargetDir $root -NoBackup -Tier $checkTier
        $m = Assert-ManifestSources $root
        $cliEntry = $m.entries | Where-Object { $_.path -eq 'Plugin\PerfOpt\Tools\perfopt_cli.py' }
        if (!$cliEntry) { throw "Missing perfopt_cli.py entry in $checkTier manifest" }
        if ($cliEntry.source -ne 'Tools\perfopt_cli.py') {
            throw "Unexpected perfopt_cli.py source: $($cliEntry.source)"
        }
        # Re-run install (idempotent path) and ensure source metadata stays valid
        & $installer -TargetDir $root -NoBackup -Tier $checkTier
        $null = Assert-ManifestSources $root
        & $installer -TargetDir $root -Uninstall
        if (@(Get-ChildItem -LiteralPath $root -File -Recurse -ErrorAction SilentlyContinue).Count -ne 0) {
            throw "Orphans left after $checkTier uninstall"
        }
    } finally {
        Remove-ScratchDir $root
    }
}

$root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-v1-" + [guid]::NewGuid())
try {
    $cliDst = Join-Path $root 'Plugin\PerfOpt\Tools\perfopt_cli.py'
    [void][IO.Directory]::CreateDirectory((Split-Path $cliDst -Parent))
    [IO.File]::Copy((Join-Path $RepoRoot 'Tools\perfopt_cli.py'), $cliDst)
    $v1 = (@{ schema_version = 1; dev_link = $false; entries = @('Plugin\PerfOpt\Tools\perfopt_cli.py') } | ConvertTo-Json)
    [IO.File]::WriteAllText((Join-Path $root 'aul2box_install_manifest.json'), $v1, [Text.UTF8Encoding]::new($false))
    & $installer -TargetDir $root -Uninstall
    if (Test-Path -LiteralPath $cliDst) { throw 'Legacy v1 manifest failed to adopt and remove perfopt_cli.py' }
} finally {
    Remove-ScratchDir $root
}
Write-Host 'PASS manifest source resolution, SHA-256 verification and legacy v1 perfopt_cli.py adoption'

# A file locked during update must be recoverable on the next run.
$root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-resume-" + [guid]::NewGuid())
try {
    & $installer -TargetDir $root -Tier Core -NoBackup
    $dll = Join-Path $root 'Plugin\GfxCore\GfxCore.aux2'
    $lock = [IO.File]::Open($dll, 'Open', 'Read', 'None')
    $failed = $false
    try {
        & $installer -TargetDir $root -Tier Studio -NoBackup
    } catch { $failed = $true } finally { $lock.Dispose() }
    if (!$failed) { throw 'Exclusive lock did not interrupt install' }
    & $installer -TargetDir $root -Tier Studio -NoBackup
    & $installer -TargetDir $root -Uninstall
    if (@(Get-ChildItem -LiteralPath $root -File -Recurse).Count) { throw 'Orphans after interrupted upgrade' }
    $null = [IO.Directory]::CreateDirectory((Split-Path $dll -Parent))
    [IO.File]::WriteAllText($dll, 'private')
    & $installer -TargetDir $root -Uninstall
    if ([IO.File]::ReadAllText($dll) -ne 'private') { throw 'Missing-manifest uninstall touched a local file' }
} finally {
    Remove-ScratchDir $root
}
Write-Host 'PASS interrupted install recovery and missing manifest'

# Upgrade old effect labels in place, including companion labels with subfolders.
# This fixture also guards against rewriting other settings or custom folders.
$root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-menu-" + [guid]::NewGuid())
try {
    [void][IO.Directory]::CreateDirectory($root)
    $ini = Join-Path $root 'aviutl2.ini'
    $classic = 'Aul2Box\' + (-join [char[]]@(0x5B9A,0x756A,0x52B9,0x679C))
    $rotation = -join [char[]]@(0x56DE,0x8EE2)
    $old = @(
        '[Effect.ColorIO_ACES]', 'label=ColorIO\Color', 'hide=0', 'order=509',
        '[Effect.CompKit Flow Retime & Datamosh]', 'label=CompKit', 'hide=1',
        '[Effect.PerfOpt Fast Blur]', 'label=PerfOpt', 'hide=0',
        '[Effect.AudioKit Spectral De-Noise]', 'label=AudioKit',
        '[Effect.TextVec::Dispatch]', 'label=TextVec',
        "[Movement.$rotation@ExEdit_Plus]", 'label=ExEdit_Plus', 'hide=0', 'order=257',
        '[Effect.Other]', 'label=PerfOpt', 'hide=0',
        '[Effect.SmartFX Local]', 'label=SmartFX',
        '[Effect.ColorIO GPU Scopes]', 'label=ColorIO\Personal',
        '[Input.ColorIO_ACES]', 'label=ColorIO'
    )
    $expected = $old.Clone()
    foreach ($i in 1,5,8,11,13) { $expected[$i] = 'label=GfxCore' }
    $expected[15] = "label=$classic"
    $expected[16] = 'hide=1'
    $utf8 = [Text.UTF8Encoding]::new($true)
    [IO.File]::WriteAllText($ini,($old -join [Environment]::NewLine),$utf8)
    foreach ($pass in 1,2) {
        & $installer -TargetDir $root -Tier Complete -NoBackup
        $bytes = [IO.File]::ReadAllBytes($ini)
        if ($utf8.GetString($bytes) -cne ([string][char]0xFEFF + ($expected -join [Environment]::NewLine))) {
            throw "Menu migration failed on pass $pass"
        }
    }
    & $installer -TargetDir $root -Uninstall
    if (![IO.File]::Exists($ini)) { throw 'Uninstall deleted host menu settings' }
} finally {
    Remove-ScratchDir $root
}
Write-Host 'PASS menu migration, repeated upgrades, user folders, visibility, order and encoding'
