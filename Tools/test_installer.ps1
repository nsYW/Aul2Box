# Run after staging the ten binaries. All targets are brand new scratch directories.
$ErrorActionPreference = 'Stop'
$installer = Join-Path $PSScriptRoot 'install_aul2box.ps1'
$tiers = 'Core','PerfOpt','Studio','Complete'
foreach ($a in $tiers) {
    foreach ($b in $tiers) {
        $root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-install-" + [guid]::NewGuid())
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
    }
}
$root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-links-" + [guid]::NewGuid())
foreach ($mode in $false,$true,$false,$true) { & $installer -TargetDir $root -NoBackup -Tier Core -DevLink:$mode }
& $installer -TargetDir $root -Uninstall
if (Test-Path -LiteralPath "$root\Plugin\GfxCore") { throw "Junction remains" }
Write-Host 'PASS 16 tier pairs, 4 link transitions and user content retention'

# A file locked during update must be recoverable on the next run.
$root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-resume-" + [guid]::NewGuid())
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
Write-Host 'PASS interrupted install recovery and missing manifest'

# Upgrade old effect labels in place, including companion labels with subfolders.
# This fixture also guards against rewriting other settings or custom folders.
$root = Join-Path ([IO.Path]::GetTempPath()) ("aul2-menu-" + [guid]::NewGuid())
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
Write-Host 'PASS menu migration, repeated upgrades, user folders, visibility, order and encoding'
