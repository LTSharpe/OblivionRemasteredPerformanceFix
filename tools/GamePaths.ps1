<#
.SYNOPSIS
  Finds Oblivion Remastered on this PC: the Steam install (through Steam's own library list) and the folder where the
  game keeps its config and saves. Dot-source it for the functions, or run it to print what it found.

  Get-OblivionGame      Steam root, library, game folder, Binaries\Win64 (Game Pass: Binaries\WinGDK; property Win64 holds either), exe, Steam build id.
                        Finds the Steam copy first, else the Xbox / Game Pass one (<drive>:\XboxGames\...).
  Get-OblivionSavedDir  ...\My Games\Oblivion Remastered\Saved (Config\Windows, SaveGames), resolved the way the game does

  Overrides (for unusual setups): $env:OBLIVION_GAME_DIR (the game folder that contains OblivionRemastered\Binaries, or the Binaries\Win64 /
  Binaries\WinGDK folder, or the game exe; Steam, GOG and Xbox / Game Pass builds),
  $env:OBLIVION_SAVED_DIR (the Saved folder) and, with OBLIVION_GAME_DIR, $env:OBLIVION_LAUNCH_METHOD (Steam or
  Direct; default: Steam when the folder has steam_api64.dll, else Direct).

.NOTES
  Where the game writes (checked on build 19115871, 2026-10-07): the exe holds the relative path
  "../../Documents/My Games/Oblivion Remastered" and asks Windows only for the ProgramData, Documents and LocalAppData
  known folders. Taken from LocalAppData (C:\Users\<name>\AppData\Local) that path is <profile>\Documents\My Games\...,
  and that is where the game writes even when the Windows Documents folder is moved (to OneDrive, another drive):
  on the test PC Documents points to OneDrive\Documents, the game's config and saves are in <profile>\Documents, and
  only Steam Cloud's copy of the saves lands in OneDrive\Documents. So the rule here is LocalAppData\..\..\Documents,
  then the Documents known folder as a fallback, preferring whichever already has the game's Config folder.
  %USERPROFILE% is not used: LocalAppData is what the game's path is relative to.

.EXAMPLE
  tools\GamePaths.ps1
  . tools\GamePaths.ps1; (Get-OblivionGame).Win64
#>
[CmdletBinding()] param()

$script:OblivionAppId = '2623190'

function Get-SteamRoot {
    foreach ($k in 'HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam', 'HKLM:\SOFTWARE\Valve\Steam') {
        $p = Get-ItemProperty -Path $k -ErrorAction SilentlyContinue
        foreach ($v in @($p.SteamPath, $p.InstallPath)) {
            if ($v -and (Test-Path -LiteralPath $v)) { return (Resolve-Path -LiteralPath $v).Path }
        }
    }
    $null
}

<# Values of a flat key in a Valve KeyValues (.vdf/.acf) text, e.g. all "path" entries. #>
function Get-VdfValues([string]$Text, [string]$Key) {
    [regex]::Matches($Text, '"' + [regex]::Escape($Key) + '"\s+"((?:[^"\\]|\\.)*)"') | ForEach-Object { $_.Groups[1].Value -replace '\\\\', '\' }
}

$script:OblivionExeNames = [ordered]@{ Win64 = 'OblivionRemastered-Win64-Shipping.exe'; WinGDK = 'OblivionRemastered-WinGDK-Shipping.exe' }

<# The game's process names (no .exe) of both builds: Steam / GOG (Win64) and Xbox / PC Game Pass (WinGDK). For "is the game
   running" checks that must not care which build this PC has. #>
function Get-OblivionProcessNames { @($script:OblivionExeNames.Values | ForEach-Object { $_ -replace '\.exe$', '' }) }

<# Finds the game's binaries from whatever a person points at: the game folder (Steam: ...\steamapps\common\Oblivion Remastered;
   Game Pass: ...\XboxGames\The Elder Scrolls IV- Oblivion Remastered, with or without \Content), its OblivionRemastered folder,
   the Binaries folder, the Win64 or WinGDK folder, or the game exe itself. Win64 (exe OblivionRemastered-Win64-Shipping.exe)
   is tried before WinGDK (OblivionRemastered-WinGDK-Shipping.exe) at every level. Returns $null if no exe is there; else
   GameDir (the folder that contains OblivionRemastered\Binaries), Bin (the folder with the exe and the DLLs), Exe, ExeName,
   ProcessName and Layout (Win64 or WinGDK). #>
function Resolve-OblivionBinaries([string]$Path) {
    if (-not $Path) { return $null }
    $p = $Path.Trim().Trim('"').TrimEnd('\', '/')
    if (-not $p) { return $null }
    if (Test-Path -LiteralPath $p -PathType Leaf) { $p = Split-Path $p }   # the exe itself: its folder
    foreach ($rel in '', '{L}', 'Binaries\{L}', 'OblivionRemastered\Binaries\{L}', 'Content\OblivionRemastered\Binaries\{L}') {
        foreach ($layout in $script:OblivionExeNames.Keys) {
            $dir = if ($rel) { Join-Path $p ($rel -replace '\{L\}', $layout) } else { $p }
            $exe = Join-Path $dir $script:OblivionExeNames[$layout]
            if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { continue }
            $gameDir = if ($rel -eq '') { $dir } else { $p }
            # the folder that contains OblivionRemastered\Binaries: when the path was the Binaries side, go up to it
            $parent = Split-Path $dir
            if ((Split-Path $dir -Leaf) -ieq $layout -and (Split-Path $parent -Leaf) -ieq 'Binaries' -and (Split-Path (Split-Path $parent) -Leaf) -ieq 'OblivionRemastered') {
                $gameDir = Split-Path (Split-Path $parent)
            }
            return [pscustomobject]@{ GameDir = $gameDir; Bin = $dir; Exe = $exe; ExeName = $script:OblivionExeNames[$layout]
                ProcessName = ($script:OblivionExeNames[$layout] -replace '\.exe$', ''); Layout = $layout }
        }
    }
    $null
}

<# The Xbox / PC Game Pass install: <drive>:\XboxGames\The Elder Scrolls IV- Oblivion Remastered (the Xbox app's own spelling;
   older notes say " - ") on every fixed drive; the game's files are in its Content folder. $null if there is none. #>
function Find-GamePassOblivion {
    try {
        foreach ($dr in [IO.DriveInfo]::GetDrives() | Where-Object { $_.DriveType -eq 'Fixed' -and $_.IsReady }) {
            foreach ($gn in 'The Elder Scrolls IV- Oblivion Remastered', 'The Elder Scrolls IV - Oblivion Remastered') {
                $r = Resolve-OblivionBinaries (Join-Path $dr.RootDirectory.FullName "XboxGames\$gn")
                if ($r) { return $r }
            }
        }
    } catch { }
    $null
}

function New-OblivionGameInfo($r, [string]$Source, [string]$Launch, $SteamDll, $SteamRoot, $Library, $BuildId) {
    [pscustomobject]@{ Source = $Source; LaunchMethod = $Launch; SteamDll = $SteamDll
        SteamRoot = $SteamRoot; Library = $Library; GameDir = $r.GameDir
        Win64 = $r.Bin; Exe = $r.Exe; BuildId = $BuildId
        Layout = $r.Layout; ExeName = $r.ExeName; ProcessName = $r.ProcessName }
}

function Get-OblivionGame {
    if ($env:OBLIVION_GAME_DIR) {
        $r = Resolve-OblivionBinaries $env:OBLIVION_GAME_DIR
        if (-not $r) {
            throw ("OBLIVION_GAME_DIR is set to '$env:OBLIVION_GAME_DIR', but the game was not found there: no $($script:OblivionExeNames.Win64) and no $($script:OblivionExeNames.WinGDK). " +
                   "Set it to the game folder (Steam: ...\steamapps\common\Oblivion Remastered; Xbox / Game Pass: ...\XboxGames\The Elder Scrolls IV- Oblivion Remastered\Content), " +
                   "or to the Binaries\Win64 / Binaries\WinGDK folder, or to the game exe.")
        }
        $exe = $r.Exe
        $steamDll = @(
            (Join-Path $env:OBLIVION_GAME_DIR 'steam_api64.dll'),
            (Join-Path $env:OBLIVION_GAME_DIR 'steam_api.dll'),
            (Join-Path (Split-Path $exe) 'steam_api64.dll'),
            (Join-Path (Split-Path $exe) 'steam_api.dll')
        ) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
        if (-not $steamDll) {   # where the Steam build keeps it: Engine\Binaries\ThirdParty\Steamworks\Steamv153\Win64 (2026-10)
            $steamDll = Get-ChildItem -Path (Join-Path $r.GameDir 'Engine\Binaries\ThirdParty\Steamworks\*\Win64\steam_api64.dll') `
                -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
        }
        # OBLIVION_LAUNCH_METHOD picks the launch for this folder: a copy that has steam_api64.dll but is not the one Steam
        # starts (a second, separately modded copy, for example) needs Direct, or steam://rungameid starts the other copy.
        $launch = if ($env:OBLIVION_LAUNCH_METHOD) {
            switch ($env:OBLIVION_LAUNCH_METHOD.Trim()) {   # case-insensitive match; print the canonical spelling
                'Steam'  { 'Steam' }
                'Direct' { 'Direct' }
                default  { throw "OBLIVION_LAUNCH_METHOD must be Steam or Direct, not '$env:OBLIVION_LAUNCH_METHOD'" }
            }
        } elseif ($steamDll -and $r.Layout -eq 'Win64') { 'Steam' } else { 'Direct' }
        return New-OblivionGameInfo $r 'OBLIVION_GAME_DIR' $launch $steamDll (Get-SteamRoot) $null $null
    }
    if ($env:OBLIVION_LAUNCH_METHOD) { Write-Warning 'OBLIVION_LAUNCH_METHOD is set but OBLIVION_GAME_DIR is not: it is ignored (the Steam install is used).' }
    $steam = Get-SteamRoot
    $libs = New-Object System.Collections.Generic.List[string]
    if ($steam) {
        $libs.Add($steam)
        $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            foreach ($p in Get-VdfValues (Get-Content -LiteralPath $vdf -Raw) 'path') { if (-not $libs.Contains($p)) { $libs.Add($p) } }
        }
        foreach ($lib in $libs) {
            $acf = Join-Path $lib "steamapps\appmanifest_$script:OblivionAppId.acf"
            if (-not (Test-Path -LiteralPath $acf)) { continue }
            $text = Get-Content -LiteralPath $acf -Raw
            $installDir = @(Get-VdfValues $text 'installdir')[0]
            if (-not $installDir) { continue }
            $gameDir = Join-Path $lib "steamapps\common\$installDir"
            $r = Resolve-OblivionBinaries $gameDir
            if (-not $r) { continue }
            return New-OblivionGameInfo $r 'Steam' 'Steam' $null $steam $lib @(Get-VdfValues $text 'buildid')[0]
        }
    }
    # No Steam copy: the Xbox / PC Game Pass install (started directly, not through Steam)
    $gp = Find-GamePassOblivion
    if ($gp) { return New-OblivionGameInfo $gp 'GamePass' 'Direct' $null $steam $null $null }
    if (-not $steam) { throw 'Neither Steam (no Valve\Steam registry key) nor an Xbox / Game Pass install (<drive>:\XboxGames\The Elder Scrolls IV- Oblivion Remastered) was found. Set $env:OBLIVION_GAME_DIR to the game folder.' }
    throw "Oblivion Remastered (Steam app $script:OblivionAppId) not found in the Steam libraries: $($libs -join '; '), and no Game Pass install under <drive>:\XboxGames. Set `$env:OBLIVION_GAME_DIR."
}

<# The folder for the benchmark's runtime files: the command and log files shared with the in-game mod, the run status,
   the game lock, the save guard. $env:OBLV_BENCH_RUNTIME if set; else <repo>\lab when the repo has a lab folder (the
   private lab the benchmark was developed in, which keeps its files there); else <repo>\run (git-ignored). Created if
   missing. tools\Install-UE4SS.ps1 writes this path into the deployed mod, so redeploy (-ModsOnly) after changing it. #>
function Get-BenchRuntimeDir([string]$Root = (Split-Path $PSScriptRoot)) {
    $dir = if ($env:OBLV_BENCH_RUNTIME) { $env:OBLV_BENCH_RUNTIME }
           elseif (Test-Path -LiteralPath (Join-Path $Root 'lab') -PathType Container) { Join-Path $Root 'lab' }
           else { Join-Path $Root 'run' }
    New-Item -ItemType Directory -Force $dir | Out-Null
    (Resolve-Path -LiteralPath $dir).Path
}

function Get-OblivionSavedDir {
    if ($env:OBLIVION_SAVED_DIR) {
        return [pscustomobject]@{ Path = $env:OBLIVION_SAVED_DIR; Rule = 'OBLIVION_SAVED_DIR'; Exists = (Test-Path -LiteralPath $env:OBLIVION_SAVED_DIR) }
    }
    $sub = 'My Games\Oblivion Remastered\Saved'
    $candidates = New-Object System.Collections.Generic.List[object]
    $local = [Environment]::GetFolderPath('LocalApplicationData')
    if ($local) {
        $profileDocs = [IO.Path]::GetFullPath((Join-Path $local '..\..\Documents'))
        $candidates.Add([pscustomobject]@{ Path = (Join-Path $profileDocs $sub); Rule = 'LocalAppData\..\..\Documents (what the game uses)' })
    }
    $docs = [Environment]::GetFolderPath('MyDocuments')
    if ($docs) {
        $p = Join-Path $docs $sub
        if (-not ($candidates | Where-Object { $_.Path -eq $p })) { $candidates.Add([pscustomobject]@{ Path = $p; Rule = 'Documents known folder (fallback)' }) }
    }
    # The first candidate that has the game's config; else the first one (a game that never ran creates it there).
    $pick = $candidates | Where-Object { (Test-Path -LiteralPath (Join-Path $_.Path 'Config\Windows')) -or (Test-Path -LiteralPath (Join-Path $_.Path 'Config\WinGDK')) } | Select-Object -First 1
    if (-not $pick) { $pick = $candidates[0] }
    [pscustomobject]@{ Path = $pick.Path; Rule = $pick.Rule; Exists = (Test-Path -LiteralPath $pick.Path)
        Others = @($candidates | Where-Object { $_.Path -ne $pick.Path -and (Test-Path -LiteralPath $_.Path) } | ForEach-Object { $_.Path }) }
}

function Get-PresentMonAccess {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    $isMember = @($identity.Groups | ForEach-Object { $_.Value }) -contains 'S-1-5-32-559'
    $isElevated = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    $member = $identity.Name.Replace("'", "''")
    [pscustomobject]@{
        Allowed = ($isMember -or $isElevated)
        IsMember = $isMember
        IsElevated = $isElevated
        Message = if ($isMember -or $isElevated) { $null } else {
            "PresentMon is installed, but this session cannot start its ETW trace: it needs an elevated token or membership in Performance Log Users.`nIn an elevated PowerShell opened as $($identity.Name), run:`n  Add-LocalGroupMember -Group 'Performance Log Users' -Member '$member'`nThen sign out and back in before running the benchmark again. You can also run the benchmark from an elevated PowerShell session."
        }
    }
}

<# Text that is about to leave the PC (the benchmark report, the result-*.json files, log lines a result keeps): the
   absolute paths of this PC, the account name and the computer name replaced by placeholders (issue #70, reported by
   MikalaiKryvusha: a result carried the game folder). Known folders first, longest first: the game folder
   (<game folder>), the Steam library and root, the Saved folder, the kit's own folder, the Windows profile and its
   AppData / Documents / temp folders; then any other path that starts with a drive letter or a \\server\share (<path>),
   the account name and the computer name as whole words. A folder is matched with \ or / between its parts, and in JSON
   text with \\ (Protect-LocalJson). The tail of a path (\OblivionRemastered\Content\...) stays, it names nothing personal. #>
function Get-PathScrubs {
    $roots = New-Object System.Collections.Generic.List[object]
    function Add-Root([string]$p, [string]$to) {
        if ($p -and $p.Length -ge 4) { $roots.Add([pscustomobject]@{ Path = $p.TrimEnd('\', '/'); To = $to }) }
    }
    try {
        $g = Get-OblivionGame 3>$null
        Add-Root $g.GameDir '<game folder>'; Add-Root $g.Win64 "<game folder>\OblivionRemastered\Binaries\$(if ($g.Layout) { $g.Layout } else { 'Win64' })"
        Add-Root $g.Library '<steam library>'; Add-Root $g.SteamRoot '<steam>'
    } catch { }
    if ($env:OBLIVION_GAME_DIR) { Add-Root $env:OBLIVION_GAME_DIR '<game folder>' }
    try { Add-Root (Get-OblivionSavedDir).Path '<saved folder>' } catch { }
    if ($env:OBLIVION_SAVED_DIR) { Add-Root $env:OBLIVION_SAVED_DIR '<saved folder>' }
    Add-Root (Split-Path $PSScriptRoot) '<kit folder>'
    Add-Root $env:LOCALAPPDATA '<localappdata>'; Add-Root $env:APPDATA '<appdata>'; Add-Root $env:TEMP '<temp>'
    try { Add-Root ([Environment]::GetFolderPath('MyDocuments')) '<documents>' } catch { }
    Add-Root $env:USERPROFILE '<profile>'
    $scrubs = New-Object System.Collections.Generic.List[object]
    foreach ($r in ($roots | Sort-Object { $_.Path.Length } -Descending)) {
        $parts = @($r.Path -split '[\\/]' | Where-Object { $_ } | ForEach-Object { [regex]::Escape($_) })
        if (-not $parts.Count) { continue }
        $scrubs.Add(@{ From = '(?<![A-Za-z0-9_])' + ($parts -join '(?:\\|/)') + '(?=[\\/]|$|[^A-Za-z0-9_])'; To = $r.To })
    }
    $scrubs.Add(@{ From = '(?<![A-Za-z0-9_])[A-Za-z]:[\\/](?:[^\s"''<>|*?]|[ ](?=[^\\/"''<>|*?:]{0,60}[\\/]))*(?<![.:;,)\]])'; To = '<path>' })
    $scrubs.Add(@{ From = '\\\\[A-Za-z0-9._$-]+\\[^\s"''<>|*?]*'; To = '<path>' })
    foreach ($w in @(@($env:USERNAME, '<user>'), @($env:COMPUTERNAME, '<pc>'))) {
        if ($w[0] -and $w[0].Length -ge 2) { $scrubs.Add(@{ From = '(?<![A-Za-z0-9])' + [regex]::Escape($w[0]) + '(?![A-Za-z0-9])'; To = $w[1] }) }
    }
    $scrubs.Add(@{ From = '(?<=\b(pid|window)=)\S+'; To = '-' })
    , $scrubs.ToArray()
}

function Protect-LocalText([string]$s, $scrubs = $null) {
    if (-not $s) { return $s }
    if (-not $scrubs) { $scrubs = Get-PathScrubs }
    foreach ($r in $scrubs) { $s = [regex]::Replace($s, $r.From, $r.To, 'IgnoreCase') }
    $s
}

<# The same for JSON text: each string literal is unescaped (\\ -> \), scrubbed and escaped again, so a path in a result
   file is found as the folder it is and the JSON stays valid. #>
function Protect-LocalJson([string]$json, $scrubs = $null) {
    if (-not $json) { return $json }
    if (-not $scrubs) { $scrubs = Get-PathScrubs }
    $ev = [Text.RegularExpressions.MatchEvaluator] {
        param($m)
        $raw = $m.Value.Substring(1, $m.Value.Length - 2)
        $plain = try { [regex]::Unescape($raw) } catch { $raw }   # not valid JSON text: scrubbed as it stands
        $new = Protect-LocalText $plain $scrubs
        if ($new -ceq $plain) { return $m.Value }
        $sb = New-Object Text.StringBuilder
        [void]$sb.Append('"')
        foreach ($ch in $new.ToCharArray()) {
            switch ($ch) {
                '"'  { [void]$sb.Append('\"') }
                '\'  { [void]$sb.Append('\\') }
                "`n" { [void]$sb.Append('\n') }
                "`r" { [void]$sb.Append('\r') }
                "`t" { [void]$sb.Append('\t') }
                default { if ([int]$ch -lt 32) { [void]$sb.Append(('\u{0:x4}' -f [int]$ch)) } else { [void]$sb.Append($ch) } }
            }
        }
        [void]$sb.Append('"')
        $sb.ToString()
    }
    [regex]::Replace($json, '"(?:[^"\\]|\\.)*"', $ev)
}

# Run directly (not dot-sourced): print what was found.
if ($MyInvocation.InvocationName -ne '.') {
    $g = Get-OblivionGame
    $s = Get-OblivionSavedDir
    "Game ($($g.Source)): $($g.GameDir)"
    "  exe:      $($g.Exe)"
    "  launch:   $($g.LaunchMethod)$(if ($g.SteamDll) { ' (marker: ' + [IO.Path]::GetFileName($g.SteamDll) + ')' })"
    if ($g.BuildId) { "  build id: $($g.BuildId) (Steam)" }
    "Saved: $($s.Path)"
    "  rule:     $($s.Rule)$(if (-not $s.Exists) { ' (does not exist yet: start the game once)' })"
    foreach ($o in $s.Others) { "  also exists (not used by the game; e.g. Steam Cloud's copy of the saves): $o" }
}
