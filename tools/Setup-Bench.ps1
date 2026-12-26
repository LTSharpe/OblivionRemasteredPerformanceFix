<#
.SYNOPSIS
  One-command setup of the benchmark suite (not needed to use the fix): gets the two third-party tools and checks them,
  unpacks UE4SS, and makes sure the benchmark's small window-hook DLL is there (the benchmark kit ships it prebuilt;
  in a repository checkout it is built from source). Safe to run again: anything already in place and verified is kept.

  The tools:
  - PresentMon 2.6.0 (Intel, MIT licence), pinned, SHA-256 checked: frame times.
  - UE4SS (MIT licence), the official build from its own project (github.com/UE4SS-RE/RE-UE4SS): runs the benchmark
    mod inside the game. Version 4.0.0 or newer, or the older experimental build 1181 or newer (the first with the Lua
    memory fix the benchmark needs, upstream PR #1452; 4.0.0 contains it). Setup takes the newest stable release
    (UE4SS_v<version>.zip, never the zDEV- one), or with -UE4SSExperimental the newest build of the "experimental-latest"
    release (UE4SS_v<version>-<n>-g<commit>.zip; before UE4SS 4.0 these were named UE4SS_v3.0.1-<build>-g<commit>.zip).
    It checks the zip against the SHA-256 GitHub lists for it, checks that the zip has the folder layout the benchmark
    installs (dwmapi.dll next to a ue4ss\ folder with UE4SS.dll and Mods\), and records name and SHA-256 (the report
    shows them: "tested build" for the 4.0.0 or 1181 zip this benchmark was tested with, otherwise "newer than tested").
    Once unpacked, it is kept until -UpdateUE4SS.

  What it needs on the PC: Windows 10/11, Steam with Oblivion Remastered. In a repository checkout without a built hook
  DLL also the free Visual Studio 2022 Build Tools (C++ workload). Nothing is installed system-wide; downloads go to
  third_party\ in this folder.

.PARAMETER Check
  Only report what is there and what is missing. Changes nothing, downloads nothing.
.PARAMETER Offline
  Never download: use files already in third_party\ (or given with -UE4SSZip / -PresentMonExe) and fail if one is missing.
.PARAMETER UE4SSZip
  Use this UE4SS zip instead of downloading it: an official UE4SS_v4.0.0.zip (or a newer UE4SS_v<version>.zip, or an
  experimental UE4SS_v<version>-<n>-g<commit>.zip), or the older UE4SS_v3.0.1-<build>-g<commit>.zip of build 1181 or
  newer. Without it the script uses the newest such zip in third_party\, then in your Downloads folder, and only then
  downloads. $env:OBLIVION_UE4SS_ZIP works the same way as this parameter.
.PARAMETER UE4SSExperimental
  Download the newest build of the "experimental-latest" release instead of the newest stable release.
.PARAMETER AllowOtherUE4SS
  Accept a UE4SS zip whose name is not an official build of the versions above (a local build, or an older one).
  Untested with the benchmark mod: say so in any results you share. Builds before 1181 leak memory on every Lua call
  with an 'Out' parameter (upstream issue #1446). The zip still needs the folder layout described above.
.PARAMETER UpdateUE4SS
  Look for a newer official UE4SS build even if one is already unpacked, and switch to it.
.PARAMETER Install
  Kept for older instructions; there is nothing to install any more. The benchmark puts UE4SS and its mod into the
  game folder only while its own game runs (tools\Install-UE4SS.ps1 -Enable / -Disable; docs\benchmark.md, "UE4SS
  only during benchmark runs").

.EXAMPLE
  tools\Setup-Bench.ps1 -Check
  tools\Setup-Bench.ps1
  tools\Setup-Bench.ps1 -UE4SSZip $HOME\Downloads\UE4SS_v4.0.0.zip
#>
[CmdletBinding()]
param([switch]$Check, [switch]$Offline, [string]$UE4SSZip = $env:OBLIVION_UE4SS_ZIP, [string]$PresentMonExe, [switch]$AllowOtherUE4SS,
      [switch]$UpdateUE4SS, [switch]$UE4SSExperimental, [switch]$Install)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$third = Join-Path $root 'third_party'
. (Join-Path $PSScriptRoot 'GamePaths.ps1')
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

# PresentMon: pinned. Hash from the copy used on the test PC.
$presentMonPin = [pscustomobject]@{
    Name   = 'PresentMon 2.6.0 (Intel, MIT licence): frame times'
    File   = 'PresentMon-2.6.0-x64.exe'
    Urls   = @('https://github.com/GameTechDev/PresentMon/releases/download/v2.6.0/PresentMon-2.6.0-x64.exe')
    Sha256 = 'B2A706BC6AD475749E3B7E3409263AA1E6906D45BDCF993F6DBC0F660188F1AF'
    Size   = 980320
    Local  = $PresentMonExe
}
# UE4SS: an official build of 4.0.0 or newer (upstream's 4.0 release of 2026-11-12), or an older experimental build of
# 3.0.1 with build number 1181 or newer; both have the Lua memory fix the benchmark needs. The zips below are the ones
# the benchmark mod was tested with; the first is also the address setup falls back to when GitHub's release list cannot
# be read (a stable release asset, it stays).
$ue4ssRepo = 'UE4SS-RE/RE-UE4SS'
$ue4ssExperimentalTag = 'experimental-latest'
$ue4ssMinVersion = [version]'4.0.0'     # from this version on any build; below it only 3.0.1 with a build number >= $ue4ssMinBuild
$ue4ssMinBuild = 1181
$ue4ssTestedList = @(
    @{ Name = 'v4.0.0'; File = 'UE4SS_v4.0.0.zip'; Sha256 = '251AD0D1381A241750E036F5918CBF2B5D7EC58EBC608CB2DD09D459D0C81E45'; Size = 8758673
       Url = 'https://github.com/UE4SS-RE/RE-UE4SS/releases/download/v4.0.0/UE4SS_v4.0.0.zip' },
    @{ Name = 'build 1181'; File = 'UE4SS_v3.0.1-1181-g83330635.zip'; Sha256 = 'B9A166A756605B21058A64CDE93BCAAB1A855DBA3553E5C7E6CE0FA8FDFAD7B9'; Size = 8748315; Url = $null }
)
$ue4ssTested = $ue4ssTestedList[0]
# UE4SS_v4.0.0.zip (stable), UE4SS_v4.0.0-23-gf277aab8.zip (experimental, 4.x), UE4SS_v3.0.1-1221-gaea3ed6e.zip (experimental, old name)
$ue4ssNameRx = '^UE4SS_v(\d+)\.(\d+)\.(\d+)(?:-(\d+)-g[0-9a-f]+)?\.zip$'

$problems = New-Object System.Collections.Generic.List[string]
function Say([string]$s) { Write-Host $s }

function Get-DownloadsDir {
    # The Downloads known folder (it may have been moved, e.g. to OneDrive or another drive).
    try { (New-Object -ComObject Shell.Application).NameSpace('shell:Downloads').Self.Path } catch { $null }
}

function Get-Pinned($pin) {
    $dest = Join-Path $third $pin.File
    $downloads = Get-DownloadsDir
    $inDownloads = if ($downloads) { Join-Path $downloads $pin.File } else { $null }
    $candidate = if ($pin.Local) { $pin.Local }
                 elseif (Test-Path -LiteralPath $dest) { $dest }
                 elseif ($inDownloads -and (Test-Path -LiteralPath $inDownloads)) { Say "  found $inDownloads"; $inDownloads }
                 else { $null }
    if ($candidate) {
        if (-not (Test-Path -LiteralPath $candidate)) { $problems.Add("$($pin.Name): $candidate does not exist"); return }
        $hash = (Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash
        if ($hash -ne $pin.Sha256) { $problems.Add("$($pin.Name): $candidate has SHA-256 $hash, expected $($pin.Sha256)"); return }
        if ($Check) { Say "  ok    $($pin.File)"; return $candidate }
        if ($candidate -ne $dest) {
            New-Item -ItemType Directory -Force $third | Out-Null
            Copy-Item -LiteralPath $candidate -Destination $dest -Force
        }
        Say "  ok    $($pin.File) (SHA-256 checked)"
        return $dest
    }
    if ($Check) { $problems.Add("$($pin.Name): missing ($($pin.File)); setup downloads it from $($pin.Urls[0])"); return }
    if ($Offline) { $problems.Add("$($pin.Name): missing in third_party and -Offline was given"); return }
    New-Item -ItemType Directory -Force $third | Out-Null
    $tmp = "$dest.download"
    $tried = @()
    foreach ($url in $pin.Urls) {
        Say "  get   $url ($([math]::Round($pin.Size / 1MB, 1)) MB)"
        try { Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing }
        catch { $tried += "$url (download failed: $($_.Exception.Message))"; continue }
        $hash = (Get-FileHash -LiteralPath $tmp -Algorithm SHA256).Hash
        if ($hash -ne $pin.Sha256) {
            Remove-Item -LiteralPath $tmp -Force
            $tried += "$url (SHA-256 $hash, expected $($pin.Sha256); deleted)"
            continue
        }
        Move-Item -LiteralPath $tmp -Destination $dest -Force
        Say "  ok    $($pin.File) (downloaded, SHA-256 checked)"
        return $dest
    }
    $problems.Add("$($pin.Name): not available: $($tried -join '; '). Get $($pin.File) by hand and pass it with -PresentMonExe (or put it in your Downloads folder)")
}

<# Reads an official UE4SS zip name. Returns $null if it is not one, else Ok (usable without -AllowOtherUE4SS) and a Key
   that sorts newer builds higher. 4.0.0 or newer: any build. Older: only 3.0.1 with build >= 1181 (builds before it
   leak memory on every Lua call with an 'Out' parameter, upstream issue #1446). #>
function Get-UE4SSInfo([string]$name) {
    if ($name -notmatch $ue4ssNameRx) { return $null }
    $ver = [version]"$($Matches[1]).$($Matches[2]).$($Matches[3])"
    $build = if ($Matches[4]) { [int64]$Matches[4] } else { 0 }
    $ok = ($ver -ge $ue4ssMinVersion) -or ($ver -eq [version]'3.0.1' -and $Matches[4] -and $build -ge $ue4ssMinBuild)
    [pscustomobject]@{ Ok = [bool]$ok; Key = ((([int64]$ver.Major * 1000 + $ver.Minor) * 1000 + $ver.Build) * 100000 + $build) }
}
function Test-UE4SSName([string]$name) { $i = Get-UE4SSInfo $name; [bool]($i -and $i.Ok) }
function Get-UE4SSKey([string]$name) { $i = Get-UE4SSInfo $name; if ($i) { $i.Key } else { [int64]0 } }

<# The newest official UE4SS zip (a usable version) in a folder, or $null. #>
function Find-UE4SSZip([string]$dir) {
    if (-not $dir -or -not (Test-Path -LiteralPath $dir)) { return $null }
    Get-ChildItem -LiteralPath $dir -File -Filter 'UE4SS_v*.zip' -ErrorAction SilentlyContinue |
        Where-Object { Test-UE4SSName $_.Name } | Sort-Object { Get-UE4SSKey $_.Name } -Descending | Select-Object -First 1
}

<# $null if the zip has the folder layout tools\Install-UE4SS.ps1 installs (dwmapi.dll, ue4ss\UE4SS.dll, ue4ss\Mods\mods.txt,
   as in UE4SS 4.0 and the experimental builds before it since late 2026), else what is wrong with it. #>
function Test-UE4SSZipLayout([string]$zip) {
    try {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $za = [IO.Compression.ZipFile]::OpenRead($zip)
        try { $names = @($za.Entries | ForEach-Object { $_.FullName -replace '\\', '/' }) } finally { $za.Dispose() }
    } catch { return "not a readable zip ($($_.Exception.Message))" }
    $missing = @('dwmapi.dll', 'ue4ss/UE4SS.dll', 'ue4ss/Mods/mods.txt') | Where-Object { $names -notcontains $_ }
    if (-not $missing) { return $null }
    $flat = ($names -contains 'UE4SS.dll')
    "it does not have the folder layout this benchmark installs (missing: $($missing -join ', ')$(if ($flat) { '; it is the older layout with UE4SS.dll next to dwmapi.dll' }))"
}

<# Looks up the asset to download: the newest stable release (or, with -UE4SSExperimental, the newest build of the
   experimental-latest release), then the other of the two, then the tested 4.0.0 zip's own address. Returns an object
   shaped like a GitHub asset. #>
function Get-UE4SSAsset {
    $hdr = @{ 'User-Agent' = 'OblivionPerfFix-benchmark-setup' }
    $sources = @(
        @{ What = 'the newest stable release'; Uri = "https://api.github.com/repos/$ue4ssRepo/releases/latest" },
        @{ What = "the $ue4ssExperimentalTag release"; Uri = "https://api.github.com/repos/$ue4ssRepo/releases/tags/$ue4ssExperimentalTag" }
    )
    if ($UE4SSExperimental) { $sources = @($sources[1], $sources[0]) }
    $notes = @()
    foreach ($src in $sources) {
        try {
            $rel = Invoke-RestMethod -Uri $src.Uri -UseBasicParsing -Headers $hdr
            $asset = @($rel.assets | Where-Object { Test-UE4SSName $_.name } | Sort-Object { Get-UE4SSKey $_.name } -Descending) | Select-Object -First 1
            if ($asset) { Say "  using $($asset.name) from $($rel.html_url)"; return $asset }
            $notes += "$($src.What) ($($rel.tag_name)) has no UE4SS_v<version>.zip of 4.0.0 or newer (assets: $((@($rel.assets | ForEach-Object { $_.name }) -join ', ')))"
        } catch { $notes += "$($src.What) not readable ($($_.Exception.Message))" }
    }
    # GitHub's API unreachable or rate-limited, or upstream changed its names again: the tested zip's own address
    Say "  GitHub's release list gave no usable zip ($($notes -join '; ')); trying the tested build's address"
    [pscustomobject]@{ name = $ue4ssTested.File; size = $ue4ssTested.Size; digest = "sha256:$($ue4ssTested.Sha256)"; browser_download_url = $ue4ssTested.Url; Fallback = ($notes -join '; ') }
}

<# Downloads the zip chosen by Get-UE4SSAsset into third_party. Returns its path or $null. #>
function Get-UE4SSDownload {
    $asset = Get-UE4SSAsset
    $url = "$($asset.browser_download_url)"
    $manual = "Download UE4SS_v4.0.0.zip (or newer, not the zDEV- one) from https://github.com/$ue4ssRepo/releases into your Downloads folder and run this again, or pass it with -UE4SSZip"
    if ($url -notmatch '^https://github\.com/') { $problems.Add("UE4SS: unexpected download address $url. $manual"); return $null }
    New-Item -ItemType Directory -Force $third | Out-Null
    $dest = Join-Path $third $asset.name
    $tmp = "$dest.download"
    Say "  get   $url ($([math]::Round([double]$asset.size / 1MB, 1)) MB)"
    try { Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing }
    catch {
        $why = if ($asset.Fallback) { " (the release list gave nothing usable either: $($asset.Fallback))" } else { '' }
        $problems.Add("UE4SS: download failed ($($_.Exception.Message))$why. $manual"); return $null
    }
    $hash = (Get-FileHash -LiteralPath $tmp -Algorithm SHA256).Hash
    $want = if ("$($asset.digest)" -match '^sha256:([0-9a-fA-F]{64})$') { $Matches[1].ToUpper() } else { $null }
    if ($want -and $hash -ne $want) {
        Remove-Item -LiteralPath $tmp -Force
        $problems.Add("UE4SS: $($asset.name) has SHA-256 $hash, but GitHub lists $want for it (deleted). Try again later"); return $null
    }
    Move-Item -LiteralPath $tmp -Destination $dest -Force
    Say "  ok    $($asset.name) (downloaded$(if ($want) { ', SHA-256 matches GitHub''s' }))"
    $dest
}

Say 'Oblivion Remastered'
try {
    $game = Get-OblivionGame
    Say "  ok    $($game.GameDir)$(if ($game.BuildId) { " (build $($game.BuildId))" })"
    $saved = Get-OblivionSavedDir
    if ($saved.Exists) { Say "  ok    config and saves: $($saved.Path)" }
    else { $problems.Add('the game has not been started yet: start it once and go through the first-start screens to the main menu') }
} catch { $problems.Add($_.Exception.Message) }

Say 'PresentMon (pinned, SHA-256 checked)'
$presentMon = Get-Pinned $presentMonPin

Say "UE4SS (official build 4.0.0 or newer, from github.com/$ue4ssRepo)"
$ue4ssDir = Join-Path $third 'ue4ss'
# Which zip the unpacked copy came from: line 1 the build name (tools\Install-UE4SS.ps1 records it in the game folder too),
# then sha256=, tested= (Bench-Report shows them)
$ue4ssMark = Join-Path $ue4ssDir 'oblvbench-build.txt'
$haveBuild = if (Test-Path -LiteralPath $ue4ssMark) { (Get-Content -LiteralPath $ue4ssMark -TotalCount 1).Trim() }
             elseif (Test-Path -LiteralPath (Join-Path $ue4ssDir 'dwmapi.dll')) { 'an older build (no oblvbench-build.txt)' } else { $null }
$haveOk = $haveBuild -and ((Test-UE4SSName "$haveBuild.zip") -or ($AllowOtherUE4SS -and $haveBuild -notlike 'an older*'))
$zipToUse = $null
if ($UE4SSZip) {
    if (-not (Test-Path -LiteralPath $UE4SSZip)) { $problems.Add("UE4SS: $UE4SSZip does not exist") }
    elseif (-not (Test-UE4SSName (Split-Path $UE4SSZip -Leaf)) -and -not $AllowOtherUE4SS) {
        $problems.Add("UE4SS: $(Split-Path $UE4SSZip -Leaf) is not an official build this benchmark takes (UE4SS_v4.0.0.zip or newer, or UE4SS_v3.0.1-<build>-g<commit>.zip with build $ue4ssMinBuild or newer); -AllowOtherUE4SS accepts it anyway")
    } else { $zipToUse = (Resolve-Path -LiteralPath $UE4SSZip).Path }
} elseif ($haveOk -and -not $UpdateUE4SS) {
    Say "  ok    already unpacked ($haveBuild)"
} else {
    $found = Find-UE4SSZip $third
    $dl = Find-UE4SSZip (Get-DownloadsDir)
    if ($dl -and (-not $found -or (Get-UE4SSKey $dl.Name) -gt (Get-UE4SSKey $found.Name))) { Say "  found $($dl.FullName)"; $found = $dl }
    if ($found -and -not $UpdateUE4SS) { $zipToUse = $found.FullName }
    elseif ($Check) { $problems.Add($(if ($found) { "UE4SS: $($found.Name) found; -UpdateUE4SS would look for a newer one" } else { "UE4SS is not there yet (setup downloads the newest official build from github.com/$ue4ssRepo)" })) }
    elseif ($Offline) { if ($found) { $zipToUse = $found.FullName } else { $problems.Add('UE4SS: no UE4SS_v4.0.0.zip (or newer official build) in third_party or Downloads, and -Offline was given') } }
    else {
        $zipToUse = Get-UE4SSDownload
        if (-not $zipToUse -and $found) { $zipToUse = $found.FullName }
    }
}
if ($zipToUse) {
    $wantBuild = [IO.Path]::GetFileNameWithoutExtension($zipToUse)
    $hash = (Get-FileHash -LiteralPath $zipToUse -Algorithm SHA256).Hash
    $tested = if (@($ue4ssTestedList | Where-Object { $_.Sha256 -eq $hash }).Count) { 'tested build' } else { 'newer than tested' }
    if (-not (Test-UE4SSName "$wantBuild.zip")) { $tested = 'not an official build this benchmark takes: untested' }
    $keep = ($haveBuild -eq $wantBuild -and -not $UpdateUE4SS)
    $layoutError = if ($keep) { $null } else { Test-UE4SSZipLayout $zipToUse }
    if ($layoutError) {
        $problems.Add("UE4SS: $(Split-Path $zipToUse -Leaf): $layoutError. Upstream may have changed its release layout again: use the tested UE4SS_v4.0.0.zip from https://github.com/$ue4ssRepo/releases/tag/v4.0.0 with -UE4SSZip")
    }
    elseif ($keep) { Say "  ok    already unpacked ($haveBuild)" }
    elseif ($Check) { $problems.Add($(if ($haveBuild) { "third_party\ue4ss holds $haveBuild, not $wantBuild (setup replaces it)" } else { 'UE4SS is not unpacked yet (setup does it)' })) }
    elseif ($haveBuild -eq $wantBuild) { Say "  ok    $wantBuild is the newest; already unpacked" }
    else {
        if (Test-Path -LiteralPath $ue4ssDir) {
            $old = "$ue4ssDir.replaced-$(Get-Date -Format 'yyyyMMdd-HHmmss')"
            Move-Item -LiteralPath $ue4ssDir -Destination $old
            Say "  moved the previous copy ($haveBuild) to $old"
        }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($zipToUse, $ue4ssDir)
        if ((Split-Path $zipToUse) -ne $third) { Copy-Item -LiteralPath $zipToUse -Destination $third -Force }
        Say "  ok    unpacked $wantBuild ($tested; SHA-256 $hash)"
    }
    if (-not $Check -and -not $layoutError -and (Test-Path -LiteralPath $ue4ssDir)) {
        $mark = @($wantBuild, "sha256=$hash", "tested=$tested", "source=https://github.com/$ue4ssRepo/releases")
        if ((Test-Path -LiteralPath $ue4ssMark) -and ((Get-Content -LiteralPath $ue4ssMark) -join '|') -eq ($mark -join '|')) { } else { Set-Content -LiteralPath $ue4ssMark $mark -Encoding ascii }
    }
    if (-not $layoutError -and $tested -ne 'tested build') { Say "  NOTE  $wantBuild is $tested with the benchmark mod (tested: $(($ue4ssTestedList | ForEach-Object { $_.File }) -join ', ')); the report says so" }
}

Say 'Benchmark window hook (tools\benchhook)'
$hookDll = Join-Path $PSScriptRoot 'benchhook\build\OblvBenchHook.dll'
$prebuilt = & (Join-Path $PSScriptRoot 'benchhook\build.ps1') -Prebuilt 2>$null
if ($prebuilt) { Say "  ok    $prebuilt" }
else {
    $vcvars = & (Join-Path $PSScriptRoot 'Find-VCVars.ps1') 2>$null
    if (-not $vcvars) { $problems.Add('the window hook DLL is not there and Visual Studio 2022 C++ build tools were not found to build it: use the benchmark kit (OblivionPerfFix-<version>-Benchmark.zip, it has the DLL built), or install "Build Tools for Visual Studio 2022" (Desktop development with C++). Without the hook the game window would show and take the focus during runs') }
    elseif ($Check) { Say "  ok    compiler: $vcvars (setup builds the DLL)" }
    else {
        try { $hook = & (Join-Path $PSScriptRoot 'benchhook\build.ps1') | Select-Object -Last 1; Say "  ok    $hook" }
        catch { $problems.Add("bench hook build failed: $($_.Exception.Message)") }
    }
}

if ($game) {
    # Nothing to install: the benchmark puts UE4SS into the game only while its own game runs.
    try { Say "UE4SS in the game folder: $(& (Join-Path $PSScriptRoot 'Install-UE4SS.ps1') -Status -GameDir $game.GameDir) (the benchmark enables it only for its own games)" } catch { }
}

''
if ($problems.Count) {
    'Needs attention:'
    $problems | ForEach-Object { "  - $_" }
    'SETUP-RESULT incomplete'
    exit 1
}
if ($Check) { 'SETUP-RESULT ok (checked only)' }
else { 'SETUP-RESULT ok. Next: tools\Bench-Report.ps1 (docs\benchmark.md)' }
