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
    if ($route -match ':SELECT|@RaceStart|:START' -or $route -notmatch '!ReplayDetails:CROSS') { throw 'Route must stop at details, before verified Play/camera.' }
    if (($route -split ',').Count -gt 256) { throw 'Route exceeds the engine input table.' }
    $checks++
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
