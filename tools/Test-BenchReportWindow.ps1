<#
.SYNOPSIS
  Report-only regression test of Bench-Report.ps1's window-size check. No game, no Steam: it writes made-up runs
  (result.json only) into a temporary folder, runs Bench-Report.ps1 -Base / -Test / -OutDir on them in a child
  PowerShell, and checks report.md and the REPORT-RESULT line. Prints one PASS / FAIL line per check; exit code 1 when
  one fails. The temporary folder is removed afterwards.

  Issue #84 (reported by MikalaiKryvusha): a stock run at 1920x1080 against a fix run at 3840x2160 gave
  "REPORT-RESULT ok" and a -16 % change; the report neither showed nor checked the window size.

.EXAMPLE
  tools\Test-BenchReportWindow.ps1
#>
[CmdletBinding()] param()
$ErrorActionPreference = 'Stop'
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
$report = Join-Path $PSScriptRoot 'Bench-Report.ps1'
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("opf-reportwindow-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $tmp | Out-Null

$script:fail = 0; $script:pass = 0
function Check([string]$what, [bool]$ok, [string]$detail = '') {
    if ($ok) { $script:pass++; "PASS $what" } else { $script:fail++; "FAIL $what$(if ($detail) { "`n   $detail" })" }
}

# One made-up run: the fields Bench-Report reads, one perf session with one flight. $window = $null: an older result
# without the field.
function New-Run([string]$name, $window, [double]$fps) {
    $dir = Join-Path $tmp $name
    New-Item -ItemType Directory -Force $dir | Out-Null
    $settings = [ordered]@{ 'r.ScreenPercentage' = 58; 'Altar.UpscalingMethod' = 1 }
    if ($window) { $settings['window'] = $window }
    $r = [ordered]@{
        game     = [ordered]@{ build = '19115871' }
        system   = [ordered]@{ cpu = 'Test CPU'; gpu = 'Test GPU'; gpuDriver = '1.0' }
        profile  = [ordered]@{ name = 'own'; own = $true }
        sessions = @([ordered]@{
            kind       = 'perf'
            settings   = $settings
            perfFixLog = @('2026-12-12 10:00:00.000 [core] OblivionPerfFix 2.0.1 loaded')
            scenes     = @([ordered]@{ id = 'ic-flight'; type = 'fly'; fps = $fps; low1 = $fps * 0.6; worstMs = 60; hitches = 3
                                       threads = [ordered]@{ GameThread = [ordered]@{ msPerFrame = 1000 / $fps } }; gpuBusyMs = 900 / $fps })
        })
    }
    [IO.File]::WriteAllText((Join-Path $dir 'result.json'), ($r | ConvertTo-Json -Depth 8), (New-Object Text.UTF8Encoding $false))
    $dir
}
function Invoke-Report([string[]]$base, [string[]]$test, [string]$out) {
    $q = { param($a) ($a | ForEach-Object { "'" + ($_ -replace "'", "''") + "'" }) -join ',' }
    $cmd = "& '$($report -replace "'", "''")' -Base $(& $q $base) -Test $(& $q $test) -OutDir '$($out -replace "'", "''")'"
    $lines = @(& powershell -NoProfile -ExecutionPolicy Bypass -Command $cmd 2>&1 | ForEach-Object { "$_" })
    $md = Join-Path $out 'report.md'
    [pscustomobject]@{
        Result = "$(@($lines | Where-Object { $_ -like 'REPORT-RESULT*' }) | Select-Object -Last 1)"
        Md     = if (Test-Path -LiteralPath $md) { [IO.File]::ReadAllText($md) } else { '' }
        Code   = $LASTEXITCODE
        Out    = $lines
    }
}

try {
    $s1080 = New-Run 'stock-1080' '1920x1080' 50.4
    $f2160 = New-Run 'fix-2160' '3840x2160' 42.1
    $s2160 = New-Run 'stock-2160' '3840x2160' 40.0
    $s2160b = New-Run 'stock-2160-r2' '3840x2160' 40.5
    $f1080 = New-Run 'fix-1080-r2' '1920x1080' 51.0
    $old = New-Run 'fix-old' $null 44.0

    # 1. the #84 pair: stock 1920x1080, fix 3840x2160, otherwise the same kind of run
    $r = Invoke-Report @($s1080) @($f2160) (Join-Path $tmp 'out1')
    Check '#84 pair: REPORT-RESULT not-comparable (non-zero exit)' ($r.Result -like 'REPORT-RESULT not-comparable *' -and $r.Code -ne 0) "$($r.Result) (exit $($r.Code))"
    Check '#84 pair: report.md marks it Not comparable, naming both sizes' ($r.Md -match '\*\*Not comparable\*\* \| the runs were measured at different window sizes \(1920x1080, 3840x2160\)')
    Check '#84 pair: each size with its run labels' ($r.Md -match [regex]::Escape("1920x1080 (client area): stock stock-1080") -and $r.Md -match [regex]::Escape("3840x2160 (client area): fix fix-2160"))

    # 2. two copies of one run that differ only in the window field
    $twin = Join-Path $tmp 'fix-2160-twin'
    New-Item -ItemType Directory -Force $twin | Out-Null
    $json = [IO.File]::ReadAllText((Join-Path $f2160 'result.json'))
    [IO.File]::WriteAllText((Join-Path $twin 'result.json'), ($json -replace '3840x2160', '2560x1440'), (New-Object Text.UTF8Encoding $false))
    $r = Invoke-Report @($f2160) @($twin) (Join-Path $tmp 'out2')
    Check 'copies differing only in the window: not-comparable' ($r.Result -like 'REPORT-RESULT not-comparable *') $r.Result

    # 3. the same size everywhere: ok, the size printed once for every run
    $r = Invoke-Report @($s2160) @($f2160) (Join-Path $tmp 'out3')
    Check 'same size: REPORT-RESULT ok (exit 0)' ($r.Result -like 'REPORT-RESULT ok *' -and $r.Code -eq 0) "$($r.Result) (exit $($r.Code))"
    Check 'same size: the size shown, no Not comparable row' ($r.Md -match '\| Game window size \| 3840x2160 \(client area\), every run \|' -and $r.Md -notmatch 'different window sizes')

    # 4. two rounds, the mismatch only within the fix side (stock 4K both, fix 4K then 1080p)
    $r = Invoke-Report @($s2160, $s2160b) @($f2160, $f1080) (Join-Path $tmp 'out4')
    Check 'two rounds, mixed within the fix side: not-comparable' ($r.Result -like 'REPORT-RESULT not-comparable *') $r.Result
    Check 'two rounds: the odd run named with its size' ($r.Md -match [regex]::Escape("1920x1080 (client area): fix fix-1080-r2"))

    # 5. an older result without the field: shown as not recorded, not flagged on its own
    $r = Invoke-Report @($s2160) @($old) (Join-Path $tmp 'out5')
    Check 'older result without the window field: ok, shown as not recorded' ($r.Result -like 'REPORT-RESULT ok *' -and $r.Md -match [regex]::Escape("not recorded: fix fix-old")) $r.Result

    # 6. a 0x0 size (the window was gone when it was read) counts as not recorded, no false flag
    $zero = New-Run 'fix-zero' '0x0' 44.0
    $r = Invoke-Report @($s2160) @($zero) (Join-Path $tmp 'out6')
    Check '0x0 window size: ok, shown as not recorded' ($r.Result -like 'REPORT-RESULT ok *' -and $r.Md -match [regex]::Escape("not recorded: fix fix-zero") -and $r.Md -notmatch '0x0') $r.Result
}
finally {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
}

"`n$($script:pass) PASS, $($script:fail) FAIL"
if ($script:fail) { exit 1 }
