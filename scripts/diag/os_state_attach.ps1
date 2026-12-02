<#
.SYNOPSIS
  Start os_state.exe on the gt5.exe that -Exe names, once its log shows the guest VM base. Run it beside a
  normal gt5boot.ps1 run (separate shell or Start-Job); it ends when the game exits or after -Seconds.
  The guest thread table's offset comes from -Map, which must be the map of exactly that executable.
#>
param(
    [Parameter(Mandatory)] [string]$Exe,
    [Parameter(Mandatory)] [string]$Map,
    [Parameter(Mandatory)] [string]$Log,
    [Parameter(Mandatory)] [string]$Out,
    [Parameter(Mandatory)] [string]$Tool,
    [int]$Seconds = 240,
    [int]$PeriodMs = 250,
    [string]$ClockEa = '421850BC'
)
$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path -LiteralPath $Exe).Path
$mapText = Get-Content -LiteralPath $Map -TotalCount 300000
$load = [Convert]::ToUInt64((($mapText | Select-String 'Preferred load address is ([0-9a-fA-F]+)' | Select-Object -First 1).Matches[0].Groups[1].Value), 16)
$va = [Convert]::ToUInt64((($mapText | Select-String '\s+g_ppu_threads\s+([0-9a-fA-F]{16})\s' | Select-Object -First 1).Matches[0].Groups[1].Value), 16)
$rva = '{0:X}' -f ($va - $load)
$deadline = (Get-Date).AddSeconds(180)
$proc = $null
while (-not $proc) {
    if ((Get-Date) -gt $deadline) { throw 'gt5.exe did not start' }
    $proc = Get-Process gt5 -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe } | Select-Object -First 1
    if (-not $proc) { Start-Sleep -Milliseconds 200 }
}
$base = $null
while (-not $base) {
    if ($proc.HasExited -or (Get-Date) -gt $deadline) { throw 'no VM base' }
    if (Test-Path -LiteralPath $Log) {
        $m = Select-String -LiteralPath $Log -Pattern 'VM initialised \(base=([0-9a-fA-F]+)\)' | Select-Object -First 1
        if ($m) { $base = $m.Matches[0].Groups[1].Value }
    }
    if (-not $base) { Start-Sleep -Milliseconds 200 }
}
& $Tool $proc.Id $Out $Seconds $PeriodMs $base $ClockEa $rva
