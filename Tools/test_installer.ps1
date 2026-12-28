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
