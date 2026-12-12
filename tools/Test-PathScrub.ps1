<#
.SYNOPSIS
  Unit test of the benchmark kit's privacy scrub (GamePaths.ps1: Get-PathScrubs, Protect-LocalText, Protect-LocalJson),
  which Bench-Report.ps1 applies to report.md and the result-*.json files and Run-Benchmark.ps1 to the DLL log lines a
  result keeps. No game and no Steam needed: the folders it scrubs are made up and set through the environment of
  this process only. Prints one PASS / FAIL line per check; exit code 1 when one fails.

  Issue #70 (reported by MikalaiKryvusha): a result carried the game folder, which the old scrub did not know, and
  JSON text spells every backslash twice, so even the profile folder was missed there.

.EXAMPLE
  tools\Test-PathScrub.ps1
#>
[CmdletBinding()] param()
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'GamePaths.ps1')

# made-up folders and names (this process only)
$env:OBLIVION_GAME_DIR = 'D:\Games\Oblivion Remastered Copy (RU)'
$env:OBLIVION_SAVED_DIR = 'E:\Saves\My Games\Oblivion Remastered\Saved'
$env:USERPROFILE = 'C:\Users\Alicia'
$env:LOCALAPPDATA = 'C:\Users\Alicia\AppData\Local'
$env:APPDATA = 'C:\Users\Alicia\AppData\Roaming'
$env:TEMP = 'C:\Users\Alicia\AppData\Local\Temp'
$env:USERNAME = 'Alicia'
$env:COMPUTERNAME = 'DESKTOP-ZX81'
$scrubs = Get-PathScrubs

$script:fail = 0; $script:pass = 0
function Check([string]$what, $got, $want) {
    if ($got -ceq $want) { $script:pass++; "PASS $what" }
    else { $script:fail++; "FAIL $what`n   got:  $got`n   want: $want" }
}
function T([string]$s) { Protect-LocalText $s $scrubs }

# --- plain text
Check 'game folder with spaces (the #70 line)' `
    (T 'PluginPrefetch: reading the active plugin files of D:\Games\Oblivion Remastered Copy (RU)\OblivionRemastered\Content\Dev\ObvData\Data\ once (low priority thread)') `
    'PluginPrefetch: reading the active plugin files of <game folder>\OblivionRemastered\Content\Dev\ObvData\Data\ once (low priority thread)'
Check 'game folder, forward slashes, any case' (T 'd:/games/oblivion remastered copy (ru)/OblivionRemastered/x.log') '<game folder>/OblivionRemastered/x.log'
Check 'sibling folder with the same start is not the game folder' (T 'D:\Games\Oblivion Remastered Copy (RU)2\x.log') '<path>'
Check 'Saved folder' (T 'E:\Saves\My Games\Oblivion Remastered\Saved\Config\Windows\Engine.ini') '<saved folder>\Config\Windows\Engine.ini'
Check 'profile folder' (T 'C:\Users\Alicia\Documents\x.txt') '<profile>\Documents\x.txt'
Check 'LocalAppData before the profile' (T 'C:\Users\Alicia\AppData\Local\AMD\DxcCache') '<localappdata>\AMD\DxcCache'
Check 'user name and PC name as words' (T 'Alicia on DESKTOP-ZX81 (AliciaX stays)') '<user> on <pc> (AliciaX stays)'
Check 'any other drive path' (T 'saved to F:\Backups\run1\log.txt: done') 'saved to <path>: done'
Check 'drive path with forward slashes' (T 'D:/Other/x/y.dll') '<path>'
Check 'network path' (T 'copied from \\NAS01\share\bench\x.json now') 'copied from <path> now'
Check 'process id and window handle' (T 'game pid=4711 window=0x1F2') 'game pid=- window=-'
$same = 'game exe: TimeDateStamp 0xF19077A4; exe+0x4987D87 < OPF+0xCBBF3; 00:10:23.113; Windows 11 (10.0 build 26200); OBSE\Plugins\OblivionPerfFix.log; tools\Bench-Report.ps1; 58%'
Check 'nothing else changes' (T $same) $same

# --- JSON text: backslashes are doubled, quotes and line breaks escaped
$obj = [ordered]@{
    perfFixLog = @('2026-12-08 00:10:23.124 [prefetch] PluginPrefetch: reading the active plugin files of D:\Games\Oblivion Remastered Copy (RU)\OblivionRemastered\Content\Dev\ObvData\Data\ once (low priority thread)')
    warnings   = @("stopped: 'x' failed: C:\Users\Alicia\Kit\bench.lua:762`nnext line `"E:\Saves\My Games\Oblivion Remastered\Saved\SaveGames`" quoted", 'plain text, 3840x2160, 72.5 fps')
    system     = [ordered]@{ cpu = 'AMD Ryzen 7'; pc = 'DESKTOP-ZX81'; note = 'Alicia' }
    number     = 72.5
}
$json = $obj | ConvertTo-Json -Depth 6
$out = Protect-LocalJson $json $scrubs
$back = $null
try { $back = $out | ConvertFrom-Json } catch { }
Check 'JSON stays valid' ($null -ne $back) $true
if ($back) {
    Check 'JSON: game folder (doubled backslashes)' $back.perfFixLog[0] '2026-12-08 00:10:23.124 [prefetch] PluginPrefetch: reading the active plugin files of <game folder>\OblivionRemastered\Content\Dev\ObvData\Data\ once (low priority thread)'
    Check 'JSON: profile folder, line break and quoted Saved folder' $back.warnings[0] "stopped: 'x' failed: <profile>\Kit\bench.lua:762`nnext line `"<saved folder>\SaveGames`" quoted"
    Check 'JSON: other strings and numbers untouched' ("$($back.warnings[1]) | $($back.system.cpu) | $($back.number)") 'plain text, 3840x2160, 72.5 fps | AMD Ryzen 7 | 72.5'
    Check 'JSON: PC name and user name' ("$($back.system.pc) $($back.system.note)") '<pc> <user>'
}
Check 'JSON: no folder, user or PC name left in the text' ([bool]($out -match 'Remastered Copy|Alicia|ZX81|Users|[A-Za-z]:\\')) $false
Check 'JSON: scrubbing twice changes nothing' (Protect-LocalJson $out $scrubs) $out

"`n$($script:pass) PASS, $($script:fail) FAIL"
if ($script:fail) { exit 1 }
