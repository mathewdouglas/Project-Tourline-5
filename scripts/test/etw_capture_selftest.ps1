<#
Checks scripts/diag/etw_capture.ps1 without elevation or a real trace: a stand-in wpr logs its arguments, a text
file plays the clock. Cases: non-elevated refusal (real path), success, clock stall, clock reset, unreadable clock,
wall limit, failing marker, start never reached. Every wpr call must end with -instancename <the run's own>, and a
failure after start must cancel that instance only.
#>
$ErrorActionPreference = 'Stop'
$cap = Join-Path $PSScriptRoot '..\diag\etw_capture.ps1'
$root = Join-Path ([IO.Path]::GetTempPath()) ('etwcap-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$fail = 0
function Check($name, $ok) { if ($ok) { Write-Host "PASS $name" } else { Write-Host "FAIL $name"; $script:fail++ } }
try {
    $wprLog = Join-Path $root 'wpr.log'
    $fake = Join-Path $root 'wpr.cmd'
    Set-Content -Encoding ascii $fake "@echo %* >> `"$wprLog`"`r`n@if `"%1`"==`"-marker`" if exist `"$root\markerfail`" exit /b 5`r`n@exit /b 0"
    $clockFile = Join-Path $root 'clock.txt'
    $player = Start-Process powershell -ArgumentList '-NoProfile', '-Command', 'Start-Sleep 120' -PassThru -WindowStyle Hidden

    # Real path, not elevated: must refuse before anything.
    try { & $cap -Exe $env:ComSpec -Log (Join-Path $root 'x.out') -Out (Join-Path $root 'real'); Check 'refuses unelevated' $false }
    catch { Check 'refuses unelevated' ($_.Exception.Message -like 'Not elevated*' -and -not (Test-Path (Join-Path $root 'real'))) }

    function Run-Case($name, [scriptblock]$clockScript, [int]$maxRec = 25, [int]$wait = 30) {
        Remove-Item $wprLog -ErrorAction SilentlyContinue
        Set-Content $clockFile '0'
        $job = Start-Job -ArgumentList $clockFile -InitializationScript { function W($f, $v) { [IO.File]::WriteAllText("$f.new", "$v"); Move-Item -Force "$f.new" $f } } -ScriptBlock $clockScript
        $out = Join-Path $root $name
        $err = $null
        try { & $cap -Out $out -StartMs 1000 -StopMs 2000 -WprPath $fake -TestClockFile $clockFile -TestPid $player.Id `
                  -MaxRecordSeconds $maxRec -WaitSeconds $wait -MinFreeGB 0 }
        catch { $err = $_.Exception.Message; Write-Host "  [$name] $err" }
        Stop-Job $job; Remove-Job $job -Force
        $calls = if (Test-Path $wprLog) { @(Get-Content $wprLog) } else { @() }
        $json = Get-Content (Join-Path $out 'capture.json') -Raw | ConvertFrom-Json
        [pscustomobject]@{ err = $err; calls = $calls; json = $json }
    }
    $step = { param($f) $v = 0; while ($true) { $v += 50; W $f $v; Start-Sleep -Milliseconds 50 } }
    $r = Run-Case 'ok' $step
    $inst = $r.json.instance
    Check 'ok: result' ($r.json.result -eq 'ok' -and -not $r.err)
    Check 'ok: start, 2 markers, stop' ($r.calls.Count -eq 4 -and $r.calls[0] -match '^-start CPU -start GPU -filemode' -and $r.calls[3] -match '^-stop ')
    Check 'ok: instancename last on every call' (@($r.calls | Where-Object { $_.Trim() -notmatch "-instancename $inst$" }).Count -eq 0)
    Check 'ok: marker timing kept' ($r.json.markers.Count -eq 2 -and $null -ne $r.json.markers[0].marker_ms)

    $r = Run-Case 'stall' { param($f) $v = 0; while ($v -lt 1500) { $v += 50; W $f $v; Start-Sleep -Milliseconds 50 }; Start-Sleep 60 }
    Check 'stall: cancelled own instance' ($r.err -like '*stalled*' -and $r.calls[-1].Trim() -eq "-cancel -instancename $($r.json.instance)")
    $r = Run-Case 'reset' { param($f) $v = 0; while ($v -lt 1500) { $v += 50; W $f $v; Start-Sleep -Milliseconds 50 }; W $f 10; Start-Sleep 60 }
    Check 'reset: cancelled' ($r.err -like '*went back*' -and $r.calls[-1] -match '^-cancel -instancename')
    $r = Run-Case 'unreadable' { param($f) $v = 0; while ($v -lt 1500) { $v += 50; W $f $v; Start-Sleep -Milliseconds 50 }; W $f 'x'; Start-Sleep 60 }
    Check 'unreadable: cancelled' ($r.err -like '*unreadable*' -and $r.calls[-1] -match '^-cancel -instancename')
    $r = Run-Case 'wall' { param($f) $v = 0; while ($true) { $v += 1; W $f (1000 + $v); Start-Sleep -Milliseconds 100 } } 2
    Check 'wall limit: cancelled' ($r.err -like '*wall*' -and $r.calls[-1] -match '^-cancel -instancename')
    New-Item (Join-Path $root 'markerfail') | Out-Null
    $r = Run-Case 'marker' $step
    Remove-Item (Join-Path $root 'markerfail')
    Check 'marker failure: cancelled' ($r.err -like '*marker*' -and $r.calls[-1] -match '^-cancel -instancename')
    $r = Run-Case 'nostart' { param($f) W $f 5; Start-Sleep 60 } 25 3
    Check 'start never reached: nothing started' ($r.err -like '*never reached*' -and $r.calls.Count -eq 0)
} finally {
    if ($player -and -not $player.HasExited) { Stop-Process -Id $player.Id -Force }
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail) { throw "$fail check(s) failed" } else { 'etw_capture selftest: all PASS' }

