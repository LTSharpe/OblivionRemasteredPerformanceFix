<#
.SYNOPSIS
  Unit test of the game finder in GamePaths.ps1 (Resolve-OblivionBinaries, Get-OblivionGame with OBLIVION_GAME_DIR, the
  process names), with made-up folders and empty dummy exes. No game, no Steam, no Xbox app needed. Exit code 0 = all passed.
.EXAMPLE
  powershell -NoProfile -File tools\Test-GamePaths.ps1
#>
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'GamePaths.ps1')
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("gp-test-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
$fail = 0
function Check([string]$name, $got, $want) {
    if ("$got" -eq "$want") { Write-Host "ok   $name" } else { Write-Host "FAIL $name`n     got  : $got`n     want : $want"; $script:fail++ }
}
function New-Game([string]$root, [string]$layout) {
    $bin = Join-Path $root "OblivionRemastered\Binaries\$layout"
    New-Item -ItemType Directory -Force $bin | Out-Null
    New-Item -ItemType File -Force (Join-Path $bin "OblivionRemastered-$layout-Shipping.exe") | Out-Null
}
try {
    $steam = Join-Path $tmp 'steam\Oblivion Remastered'
    $gp = Join-Path $tmp 'XboxGames\The Elder Scrolls IV- Oblivion Remastered\Content'
    New-Game $steam 'Win64'; New-Game $gp 'WinGDK'
    $steamBin = Join-Path $steam 'OblivionRemastered\Binaries\Win64'
    $gpBin = Join-Path $gp 'OblivionRemastered\Binaries\WinGDK'

    foreach ($in in @($steam, "$steam\", (Join-Path $steam 'OblivionRemastered'), (Join-Path $steam 'OblivionRemastered\Binaries'), $steamBin, (Join-Path $steamBin 'OblivionRemastered-Win64-Shipping.exe'))) {
        $r = Resolve-OblivionBinaries $in
        Check "Steam from '$($in.Substring($tmp.Length))' bin" $r.Bin $steamBin
        Check "Steam from '$($in.Substring($tmp.Length))' gameDir" $r.GameDir $steam
    }
    $r = Resolve-OblivionBinaries $steam
    Check 'Steam exe' $r.Exe (Join-Path $steamBin 'OblivionRemastered-Win64-Shipping.exe')
    Check 'Steam layout / process' "$($r.Layout) $($r.ProcessName)" 'Win64 OblivionRemastered-Win64-Shipping'
    foreach ($in in @($gp, (Split-Path $gp), (Join-Path $gp 'OblivionRemastered'), (Join-Path $gp 'OblivionRemastered\Binaries'), $gpBin, (Join-Path $gpBin 'OblivionRemastered-WinGDK-Shipping.exe'))) {
        $r = Resolve-OblivionBinaries $in
        Check "GamePass from '$($in.Substring($tmp.Length))' bin" $r.Bin $gpBin
        Check "GamePass from '$($in.Substring($tmp.Length))' gameDir" $r.GameDir $gp
    }
    $r = Resolve-OblivionBinaries $gp
    Check 'GamePass layout / process' "$($r.Layout) $($r.ProcessName)" 'WinGDK OblivionRemastered-WinGDK-Shipping'
    Check 'nothing there' ($null -eq (Resolve-OblivionBinaries (Join-Path $tmp 'nothing'))) $true
    Check 'empty path' ($null -eq (Resolve-OblivionBinaries '')) $true
    Check 'process names' ((Get-OblivionProcessNames) -join ',') 'OblivionRemastered-Win64-Shipping,OblivionRemastered-WinGDK-Shipping'

    # Get-OblivionGame through the override
    $env:OBLIVION_LAUNCH_METHOD = $null
    $env:OBLIVION_GAME_DIR = $steam
    $g = Get-OblivionGame
    Check 'override Steam folder: Win64 / Exe' "$($g.Win64)|$($g.Exe)" "$steamBin|$(Join-Path $steamBin 'OblivionRemastered-Win64-Shipping.exe')"
    Check 'override Steam folder: launch (no steam_api64.dll)' $g.LaunchMethod 'Direct'
    New-Item -ItemType File -Force (Join-Path $steamBin 'steam_api64.dll') | Out-Null
    Check 'override Steam folder with steam_api64.dll: launch' (Get-OblivionGame).LaunchMethod 'Steam'
    $env:OBLIVION_GAME_DIR = $gp
    $g = Get-OblivionGame
    Check 'override GamePass Content: Win64 / Layout / ProcessName' "$($g.Win64)|$($g.Layout)|$($g.ProcessName)" "$gpBin|WinGDK|OblivionRemastered-WinGDK-Shipping"
    Check 'override GamePass: launch' $g.LaunchMethod 'Direct'
    Check 'override GamePass: GameDir' $g.GameDir $gp
    $env:OBLIVION_GAME_DIR = $gpBin
    Check 'override WinGDK folder' (Get-OblivionGame).Exe (Join-Path $gpBin 'OblivionRemastered-WinGDK-Shipping.exe')
    $env:OBLIVION_GAME_DIR = Join-Path $tmp 'nothing'
    $msg = try { Get-OblivionGame; '' } catch { $_.Exception.Message }
    Check 'override to an empty folder throws, names both exes' ($msg -match 'Win64-Shipping.exe' -and $msg -match 'WinGDK-Shipping.exe') $true
    $env:OBLIVION_GAME_DIR = $gp; $env:OBLIVION_LAUNCH_METHOD = 'Steam'
    Check 'launch override respected' (Get-OblivionGame).LaunchMethod 'Steam'
} finally {
    $env:OBLIVION_GAME_DIR = $null; $env:OBLIVION_LAUNCH_METHOD = $null
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
}
if ($fail) { Write-Host "$fail check(s) FAILED"; exit 1 }
Write-Host 'all passed'
