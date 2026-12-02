# Bounded completion-wake screen. The private per-run script owns launch and
# PRE/POST sampling. This driver MUST validate its outputs before the next arm.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$RunScript,
    [Parameter(Mandatory=$true)][string]$EvidenceDir,
    [Parameter(Mandatory=$true)][string]$Prefix,
    [Parameter(Mandatory=$true)][string]$HostLog,
    [Parameter(Mandatory=$true)][string]$MemoryLog,
    [Parameter(Mandatory=$true)][string]$Python
)
$ErrorActionPreference = 'Stop'
if ($Prefix -notmatch '^[a-zA-Z0-9_.-]+$') { throw 'Prefix must be a plain filename stem.' }
if (-not (Test-Path -LiteralPath $RunScript -PathType Leaf)) { throw 'Run script not found.' }
if (-not (Test-Path -LiteralPath $EvidenceDir -PathType Container)) { throw 'Evidence directory not found.' }
$arms = @(@('f0','0','off'), @('n1','1','on'), @('n2','1','on'), @('f3','0','off'))
foreach ($arm in $arms) {
    $tag = "$Prefix-$($arm[0])"
    if (@(Get-ChildItem -LiteralPath $EvidenceDir -Filter "$tag.*" -File).Count) {
        throw "Refusing to overwrite existing run evidence: $tag"
    }
}
foreach ($arm in $arms) {
    $tag = "$Prefix-$($arm[0])"
    if (@(Get-Process gt5, gt5_211 -ErrorAction SilentlyContinue).Count) { throw 'A game is already running.' }
    & $RunScript -Tag $tag -Kind replay -Vars @("GT5P_CWAKE=$($arm[1])", 'GT5P_CWAKE_THREAD=9qstY',
                                              'GT5P_CWAKE_CALLER=003E7458', 'GT5P_CWAKE_WID=2')
    if (-not $?) { throw "$tag run script failed; no next arm." }
    & $Python "$PSScriptRoot\cwake_validate.py" $EvidenceDir $tag --mode $arm[2] --host-log $HostLog --memory-log $MemoryLog
    if ($LASTEXITCODE -ne 0) { throw "$tag is invalid; no next arm." }
    if (@(Get-Process gt5, gt5_211 -ErrorAction SilentlyContinue).Count) { throw "$tag left a game running; no next arm." }
}
'SET COMPLETE: all four arms passed individual validity checks; performance classification is separate.'
