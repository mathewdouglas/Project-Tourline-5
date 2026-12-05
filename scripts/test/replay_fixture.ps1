# Fixture restoration refusal checks; creates only tiny synthetic files.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\gt5replay.ps1"
. "$PSScriptRoot\milestone.ps1"
if (@(Get-Process gt5, gt5_211 -ErrorAction SilentlyContinue).Count) { throw 'Run this test with the game closed.' }
$temp = Join-Path ([IO.Path]::GetTempPath()) ('gt5-replay-test-' + [guid]::NewGuid().ToString('N'))
$checks = 0
try {
    $seed = Join-Path $temp 'seed'; $run = Join-Path $temp 'run'
    New-Item -ItemType Directory -Force $seed, $run | Out-Null
    Set-Content -LiteralPath (Join-Path $run '.gt5-replay-test-root') -Value 'GT5_REPLAY_TEST_ROOT_V1'
    Set-Content -LiteralPath (Join-Path $seed 'save') -Value 'synthetic save'
    Set-Content -LiteralPath (Join-Path $seed 'replay') -Value 'synthetic replay'
    $manifest = Join-Path $temp 'fixture.json'
    $saveDest = 'gamedata/dev_hdd0/home/00000001/savedata/BCUS98114-GAME/GT5.0'
    $replayDest = 'gamedata/dev_hdd0/game/BCUS98114/USRDIR/replay/replay0002.dat'
    $good = [ordered]@{ schema=1; target='BCUS98114-v104'; seed_root=$seed; run_root=$run; game_dir=$temp; shader_cache=$temp;
        row=0; replay_file='replay0002.dat'; replay_sha256=(Get-FileHash (Join-Path $seed 'replay')).Hash;
        files=@(
            [ordered]@{source='save';destination=$saveDest;sha256=(Get-FileHash (Join-Path $seed 'save')).Hash},
            [ordered]@{source='replay';destination=$replayDest;sha256=(Get-FileHash (Join-Path $seed 'replay')).Hash}) }
    $goodJson = $good | ConvertTo-Json -Depth 5
    $goodJson | Set-Content -LiteralPath $manifest
    Initialize-GT5Replay $manifest | Out-Null
    foreach ($item in $good.files) {
        if ((Get-FileHash (Join-Path $run $item.destination)).Hash -ne $item.sha256) { throw 'Restored bytes differ.' }
        $checks++
    }
    # Every refusal must happen before either destination changes.
    $cases = @('target','hash','selected_hash','no_save','duplicate','traversal','same_root','row','unmarked')
    foreach ($case in $cases) {
        $bad = $goodJson | ConvertFrom-Json
        switch ($case) {
            target { $bad.target='BCUS98114-v211' }
            hash { $bad.files[1].sha256='0' * 64 }
            selected_hash { $bad.replay_sha256='0' * 64 }
            no_save { $bad.files=@($bad.files[1]) }
            duplicate { $bad.files=@($bad.files[0],$bad.files[1],$bad.files[1]) }
            traversal { $bad.files[1].source='../escape' }
            same_root { $bad.run_root=$seed }
            row { $bad.row=-1 }
            unmarked { Set-Content -LiteralPath (Join-Path $run '.gt5-replay-test-root') -Value 'not a replay root' }
        }
        $bad | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $manifest
        $refused = $false
        try { Initialize-GT5Replay $manifest | Out-Null } catch { $refused=$true }
        if (-not $refused) { throw "Expected refusal: $case" }
        foreach ($item in $good.files) {
            if ((Get-FileHash (Join-Path $run $item.destination)).Hash -ne $item.sha256) { throw "Refusal wrote bytes: $case" }
        }
        Set-Content -LiteralPath (Join-Path $run '.gt5-replay-test-root') -Value 'GT5_REPLAY_TEST_ROOT_V1'
        $checks++
    }
    $route = Get-GT5ReplayRoute 0
    if ($route -match ':SELECT|@RaceStart|:START|@GTLife|@ReplayTheater' -or $route -notmatch '!GTLife:CROSS') {
        throw 'PAD_HOLD must only boot and enter GT Life; later navigation is PAD_FILE only (no overlap).'
    }
    if (($route -split ',').Count -gt 256) { throw 'Route exceeds the engine input table.' }
    $checks++
    $nav = Get-GT5ReplayNav 2
    $shape = ($nav | ForEach-Object { "$($_.Anchor)+$($_.At):$($_.Button)" }) -join ','
    $expect = 'GTLife+7000:DOWN,GTLife+8000:DOWN,GTLife+9000:DOWN,GTLife+10000:DOWN,GTLife+11000:DOWN,GTLife+12000:LEFT,GTLife+13500:CROSS,' +
              'ReplayTheater+5000:UP,ReplayTheater+6000:UP,ReplayTheater+7000:UP,ReplayTheater+8000:UP,ReplayTheater+9000:RIGHT,' +
              'ReplayTheater+10500:DOWN,ReplayTheater+11500:DOWN,ReplayTheater+13000:CROSS'
    if ($shape -ne $expect) { throw "Navigation schedule changed: $shape" }; $checks++

    # PAD_FILE sender against a fake engine: a thread that, like cellPad.c, reads the file, logs an admission and
    # empties it (mode 'admit'), empties it without a log line ('silent'), or logs another mask ('wrong').
    $padPath = Join-Path $temp 'nav.replay-pad-00000000000000000000000000000000.txt'
    $logPath = Join-Path $temp 'nav.out'
    function New-FakeProc([int]$ExitAfterMs = -1) {
        $o = [pscustomobject]@{ HasExited = ($ExitAfterMs -eq 0); Sw = [Diagnostics.Stopwatch]::StartNew(); After = $ExitAfterMs }
        $o | Add-Member ScriptMethod Refresh { if ($this.After -gt 0 -and $this.Sw.ElapsedMilliseconds -ge $this.After) { $this.HasExited = $true } }
        return $o
    }
    function Start-FakeEngine([string]$Mode, [int]$Ms = 3000) {
        $ps = [powershell]::Create()
        $ps.AddScript({ param($pad, $log, $mode, $ms)
            $sw = [Diagnostics.Stopwatch]::StartNew()
            while ($sw.ElapsedMilliseconds -lt $ms) {
                Start-Sleep -Milliseconds 15
                try { $t = [IO.File]::ReadAllText($pad) } catch { continue }
                if ($t -match '^(0x[0-9A-Fa-f]+)') {
                    $m = [Convert]::ToInt32($Matches[1].Substring(2), 16)
                    if ($mode -eq 'wrong') { $m = $m -bxor 0x0100 }
                    if ($mode -ne 'silent') { [IO.File]::AppendAllText($log, ('[cellPad] PAD_FILE press 0x{0:X4}' -f $m) + "`n") }
                    [IO.File]::WriteAllText($pad, '')
                }
            } }).AddArgument($padPath).AddArgument($logPath).AddArgument($Mode).AddArgument($Ms) | Out-Null
        return @{ Ps = $ps; H = $ps.BeginInvoke() }
    }
    function Stop-FakeEngine($e) { $e.Ps.EndInvoke($e.H) | Out-Null; $e.Ps.Dispose() }
    function Reset-Nav([string]$LogText = '') { [IO.File]::WriteAllText($padPath, ''); [IO.File]::WriteAllText($logPath, $LogText) }
    function Assert-Throws([scriptblock]$b, [string]$like, [string]$what) {
        $msg = $null; try { & $b } catch { $msg = $_.Exception.Message }
        if (-not $msg -or $msg -notlike $like) { throw "${what}: expected failure '$like', got '$msg'" }
    }
    # 1. Sequential repeated commands: each DOWN waits for its own new admission past a stale history.
    Reset-Nav "[cellPad] PAD_FILE press 0x0040`n[cellPad] PAD_FILE press 0x0040`n"
    $eng = Start-FakeEngine 'admit'; $tail = New-LogTail $logPath; $fp = New-FakeProc
    foreach ($b in 'DOWN', 'DOWN', 'DOWN', 'LEFT') { Send-GT5PadCommand $fp $tail $padPath $b -TimeoutMs 2000 | Out-Null }
    Stop-FakeEngine $eng
    $adm = [regex]::Matches([IO.File]::ReadAllText($logPath), 'PAD_FILE press (0x[0-9A-F]{4})') | ForEach-Object { $_.Groups[1].Value }
    if (($adm -join ',') -ne '0x0040,0x0040,0x0040,0x0040,0x0040,0x0080') { throw "Sequential admissions wrong: $($adm -join ',')" }; $checks++
    # 1b. The file as gt5boot initialises it (Set-Content '', a bare CRLF) is empty, not a pending command.
    Reset-Nav; Set-Content -LiteralPath $padPath -Value '' -Encoding ascii
    if ((Get-Item -LiteralPath $padPath).Length -eq 0) { throw 'Expected the CRLF initialisation.' }
    $eng = Start-FakeEngine 'admit' 1500; $tail = New-LogTail $logPath
    Send-GT5PadCommand (New-FakeProc) $tail $padPath 'DOWN' -TimeoutMs 1000 | Out-Null
    Stop-FakeEngine $eng; $checks++
    # 2. Stale acknowledgement: earlier matching admissions and an emptied file without a new log line do not count.
    Reset-Nav "[cellPad] PAD_FILE press 0x0040`n"
    $eng = Start-FakeEngine 'silent' 1500; $tail = New-LogTail $logPath
    Assert-Throws { Send-GT5PadCommand (New-FakeProc) $tail $padPath 'DOWN' -TimeoutMs 800 } '*not admitted within*' 'stale ack'
    Stop-FakeEngine $eng; $checks++
    # 3. Timeout: nothing consumes; the command is written once and not repeated.
    Reset-Nav; $tail = New-LogTail $logPath
    Assert-Throws { Send-GT5PadCommand (New-FakeProc) $tail $padPath 'UP' -TimeoutMs 400 } '*not repeated*' 'timeout'
    if ([IO.File]::ReadAllText($padPath).Trim() -ne '0x0010 4') { throw 'Timed-out command was altered or repeated.' }; $checks++
    # 4. No overwrite: that still-unconsumed command blocks the next one, and the file keeps it.
    Assert-Throws { Send-GT5PadCommand (New-FakeProc) $tail $padPath 'CROSS' -TimeoutMs 400 } '*refusing to overwrite*' 'overwrite'
    if ([IO.File]::ReadAllText($padPath).Trim() -ne '0x0010 4') { throw 'Pending command was overwritten.' }; $checks++
    # 5. Process exit: before writing (nothing written), and while pending.
    Reset-Nav; $tail = New-LogTail $logPath
    Assert-Throws { Send-GT5PadCommand (New-FakeProc 0) $tail $padPath 'DOWN' } '*exited before*' 'exit before'
    if ([IO.File]::ReadAllText($padPath) -ne '') { throw 'Command written to an exited engine.' }
    Assert-Throws { Send-GT5PadCommand (New-FakeProc 200) $tail $padPath 'DOWN' -TimeoutMs 3000 } '*exited while*' 'exit pending'
    $checks++
    # 6. A different admitted mask fails closed.
    Reset-Nav; $eng = Start-FakeEngine 'wrong'; $tail = New-LogTail $logPath
    Assert-Throws { Send-GT5PadCommand (New-FakeProc) $tail $padPath 'RIGHT' -TimeoutMs 2000 } '*runtime admitted*' 'wrong mask'
    Stop-FakeEngine $eng; $checks++
    Remove-Item -LiteralPath $padPath, $logPath
    $inputFile = Join-Path $temp ('test.replay-pad-' + [guid]::NewGuid().ToString('N') + '.txt')
    Set-Content -LiteralPath $inputFile -Value 'synthetic controller input'
    Remove-GT5ReplayInput $inputFile
    if (Test-Path -LiteralPath $inputFile) { throw 'Owned input was not removed.' }; $checks++
    Remove-GT5ReplayInput $inputFile; $checks++ # already absent is harmless
    $locked = [IO.File]::Open($inputFile, [IO.FileMode]::Create, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    try {
        $original = ''
        try { try { throw 'original route failure' } finally { Remove-GT5ReplayInput $inputFile } }
        catch { $original = $_.Exception.Message }
        if ($original -ne 'original route failure' -or -not (Test-Path -LiteralPath $inputFile)) {
            throw 'Locked cleanup hid the route failure or removed an open file.'
        }; $checks++
    } finally { $locked.Dispose() }
    Remove-GT5ReplayInput $inputFile
    if (Test-Path -LiteralPath $inputFile) { throw 'Released input was not removed.' }; $checks++
    $unrelated = Join-Path $temp 'keep.txt'; Set-Content -LiteralPath $unrelated -Value 'keep'
    Remove-GT5ReplayInput $unrelated
    if (-not (Test-Path -LiteralPath $unrelated)) { throw 'Cleanup removed an unrelated file.' }; $checks++
    "PASS: $checks replay fixture/route/cleanup checks"
} finally {
    # The resolved target is the exact uniquely created test directory.
    $resolved = [IO.Path]::GetFullPath($temp)
    if ($resolved.StartsWith([IO.Path]::GetFullPath([IO.Path]::GetTempPath()), [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path $resolved -Leaf) -like 'gt5-replay-test-*') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
