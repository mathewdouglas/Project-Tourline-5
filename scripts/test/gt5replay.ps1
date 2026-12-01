# Private-fixture helpers for gt5boot.ps1 -Route replay (01.04 only).
# The fixture JSON and all game/save/replay data stay outside version control.
function Get-ReplayChild([string]$Base, [string]$Relative) {
    if ([IO.Path]::IsPathRooted($Relative)) { throw "Fixture paths must be relative: $Relative" }
    if (($Relative -split '[\\/]' | Where-Object { $_ -in @('.', '..') }).Count) { throw "Fixture path contains traversal: $Relative" }
    $basePath = [IO.Path]::GetFullPath($Base).TrimEnd('\', '/')
    $path = [IO.Path]::GetFullPath((Join-Path $basePath $Relative))
    if (-not $path.StartsWith($basePath + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Fixture path leaves its root: $Relative"
    }
    # Reject junctions/symlinks in existing ancestors, including the root.
    for ($parent = $path; $parent; $parent = Split-Path $parent -Parent) {
        if ((Test-Path -LiteralPath $parent) -and
            ((Get-Item -LiteralPath $parent -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Replay fixtures cannot traverse a reparse point: $parent"
        }
    }
    return $path
}

function Initialize-GT5Replay([string]$Manifest) {
    if (-not $Manifest) { throw '-Route replay requires -ReplayFixture <private JSON manifest>' }
    if (@(Get-Process gt5, gt5_211 -ErrorAction SilentlyContinue).Count) {
        throw 'Close the existing game before restoring the isolated replay fixture.'
    }
    $manifestPath = (Resolve-Path -LiteralPath $Manifest -ErrorAction Stop).Path
    $f = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    if ($f.schema -ne 1 -or $f.target -ne 'BCUS98114-v104') { throw 'Replay route currently supports schema 1 / BCUS98114-v104 only.' }
    if ($f.replay_file -notmatch '^replay[0-9]{4}\.dat$' -or $f.replay_sha256 -notmatch '^[0-9a-fA-F]{64}$' -or
        $null -eq $f.row -or [int]$f.row -lt 0 -or [int]$f.row -gt 30) { throw 'Invalid replay identity or Theater row.' }
    foreach ($key in @('seed_root', 'run_root', 'game_dir', 'shader_cache')) {
        if (-not $f.$key -or -not [IO.Path]::IsPathRooted($f.$key) -or -not (Test-Path -LiteralPath $f.$key -PathType Container)) {
            throw "Fixture $key must name an existing absolute directory."
        }
    }
    $seed = [IO.Path]::GetFullPath($f.seed_root).TrimEnd('\', '/')
    $run = [IO.Path]::GetFullPath($f.run_root).TrimEnd('\', '/')
    if ($run -eq $seed -or $run.StartsWith($seed + '\', [StringComparison]::OrdinalIgnoreCase) -or
        $seed.StartsWith($run + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Seed and run roots must be separate.' }
    $marker = Get-ReplayChild $run '.gt5-replay-test-root'
    if (-not (Test-Path -LiteralPath $marker) -or (Get-Content -LiteralPath $marker -Raw).Trim() -ne 'GT5_REPLAY_TEST_ROOT_V1') {
        throw 'Refusing to restore saves outside a marked, disposable replay test root.'
    }
    $drive = Get-PSDrive -Name ([IO.Path]::GetPathRoot($run).Substring(0, 1)) -ErrorAction Stop
    if ($drive.Free -lt 15GB) { throw 'Replay run drive has less than 15 GiB free.' }
    $entries = @($f.files)
    if (-not $entries.Count) { throw 'Fixture has no pinned save/replay files.' }
    $copies = @(); $seen = @{}; $hasSave = $false; $hasReplay = $false
    foreach ($entry in $entries) {
        $destRel = "$($entry.destination)".Replace('\', '/')
        if ($destRel -notmatch '^gamedata/dev_hdd0/(home/00000001/savedata/BCUS98114-GAME/[^/]+|game/BCUS98114/USRDIR/replay/[^/]+)$' -or
            $entry.sha256 -notmatch '^[0-9a-fA-F]{64}$' -or $seen.ContainsKey($destRel)) { throw "Invalid/duplicate fixture entry: $destRel" }
        $seen[$destRel] = $true
        $source = Get-ReplayChild $seed $entry.source
        $destination = Get-ReplayChild $run $destRel
        if ((Get-FileHash -LiteralPath $source -Algorithm SHA256 -ErrorAction Stop).Hash -ne $entry.sha256) { throw "Seed hash changed: $source" }
        if ($destRel -eq 'gamedata/dev_hdd0/home/00000001/savedata/BCUS98114-GAME/GT5.0') { $hasSave = $true }
        if ($destRel -eq "gamedata/dev_hdd0/game/BCUS98114/USRDIR/replay/$($f.replay_file)") {
            if ($entry.sha256 -ne $f.replay_sha256) { throw 'Selected replay hash differs from its pinned file.' }
            $hasReplay = $true
        }
        $copies += [pscustomobject]@{ Source = $source; Destination = $destination }
    }
    if (-not $hasSave -or -not $hasReplay) { throw 'Fixture must include GT5.0 and the selected replay.' }
    # Validate every source and destination before changing any file.
    foreach ($copy in $copies) {
        New-Item -ItemType Directory -Force -Path (Split-Path $copy.Destination -Parent) -ErrorAction Stop | Out-Null
        Copy-Item -LiteralPath $copy.Source -Destination $copy.Destination -Force -ErrorAction Stop
    }
    $f | Add-Member -NotePropertyName manifest_sha256 -NotePropertyValue (Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash
    return $f
}

function Open-GT5ReplayClock($Proc, $Tail) {
    if (-not ('GT5ReplayClock' -as [type])) {
        Add-Type @'
using System; using System.ComponentModel; using System.Runtime.InteropServices;
public sealed class GT5ReplayClock : IDisposable {
 [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr OpenProcess(uint a,bool i,int p);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool ReadProcessMemory(IntPtr p,IntPtr a,byte[] b,UIntPtr n,out UIntPtr r);
 [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr p);
 IntPtr handle; readonly IntPtr address; readonly byte[] bytes = new byte[4];
 public GT5ReplayClock(int pid, long vmBase) {
  handle=OpenProcess(0x410,false,pid); if(handle==IntPtr.Zero) throw new Win32Exception();
  address=new IntPtr(vmBase+0x421850BCL); // measured 01.04 Monza replay HUD milliseconds
 }
 public uint Read() {
  UIntPtr got; if(!ReadProcessMemory(handle,address,bytes,new UIntPtr(4),out got) || got.ToUInt64()!=4) throw new Win32Exception();
  return ((uint)bytes[0]<<24)|((uint)bytes[1]<<16)|((uint)bytes[2]<<8)|bytes[3];
 }
 public void Dispose() { if(handle!=IntPtr.Zero) { CloseHandle(handle); handle=IntPtr.Zero; } }
}
'@
    }
    Read-LogTail $Tail | Out-Null
    if ($Tail.Text -notmatch 'VM initialised \(base=([0-9a-fA-F]+)\)') { throw 'No guest VM base in the engine log.' }
    return [GT5ReplayClock]::new($Proc.Id, [Convert]::ToInt64($Matches[1], 16))
}

function Remove-GT5ReplayInput([string]$Path) {
    if (-not $Path) { return }
    # Only the runner's unique controller command file; never a save or replay.
    if ([IO.Path]::GetFileName($Path) -notmatch '^.+\.replay-pad-[0-9a-fA-F]{32}\.txt$') {
        Write-Warning "Replay input cleanup refused an unexpected filename: $Path" -WarningAction Continue
        return
    }
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        try {
            if (Test-Path -LiteralPath $Path -ErrorAction Stop) {
                Remove-Item -LiteralPath $Path -Force -ErrorAction Stop
            }
            return
        } catch {
            if ($attempt -lt 2) { Start-Sleep -Milliseconds 100 }
            else {
                # Cleanup must not replace the route's original exception.
                Write-Warning "Replay input cleanup left '$Path': $($_.Exception.Message)" -WarningAction Continue
            }
        }
    }
}

function Wait-GT5ReplayClock($Proc, $Clock, [uint32]$At, [int]$Timeout = 120) {
    $sw = [Diagnostics.Stopwatch]::StartNew(); $last = $Clock.Read()
    while ($sw.Elapsed.TotalSeconds -lt $Timeout) {
        $Proc.Refresh(); if ($Proc.HasExited) { throw 'Engine exited while waiting for replay clock.' }
        $now = $Clock.Read()
        if ($now -lt $last -or $now -gt 900000) { throw 'Replay clock reset or left its expected range.' }
        if ($now -ge $At) { return $now }
        $last = $now; Start-Sleep -Milliseconds 20
    }
    throw "Replay clock did not reach $At ms."
}
