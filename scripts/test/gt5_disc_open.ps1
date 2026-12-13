# Exercise the route guard without starting a game or requiring a disc.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\milestone.ps1"

$missing = "[cellFs] Open: fopen('.\input\pkg\USRDIR\GT.VOL', 'rb') failed: No such file or directory"
$joined = "[cellFs] Open: fd=3 -> 'D:/Save Data/disc-join/GT.VOL'"
foreach ($line in @($missing, "[cellFs] Open: no path mapping for '/dev_bdvd/PS3_GAME/USRDIR/GT.VOL'")) {
    try {
        Assert-GT5DiscOpen "$line`n[milestone] MusicDecode at 17078 ms"
        throw 'Missing volume accepted'
    } catch {
        if ($_.Exception.Message -notlike 'GT.VOL failed to open*') { throw }
    }
}
Assert-GT5DiscOpen "$missing`n$joined"
Assert-GT5DiscOpen "[cellFs] Open: fopen('D:/USRDIR/GT.VOL.bak', 'rb') failed: missing"
Assert-GT5DiscOpen "[milestone] MusicDecode at 17078 ms"
'PASS GT.VOL open failures, recovery, unrelated file and quiet logs'
