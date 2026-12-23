# Decompile functions of the target executable with Ghidra, headless.
#   scripts\ghidra_decomp.ps1 0xBAA9E8 0xBA97B0 ...
#
# Output goes to analysis\ghidra\out\func_XXXXXXXX.c. That folder is
# gitignored: the output is derived from the game binary and must not be
# committed or pasted into tracked files.
#
# REA cannot be used for this file: it rejects 64-bit PowerPC ELF as an
# unsupported architecture. This drives Ghidra directly. The first run imports
# the executable (no auto-analysis, about a minute); later runs reuse the
# project.
param([Parameter(ValueFromRemainingArguments = $true)] $Addrs)
$root = Split-Path $PSScriptRoot -Parent
$local = Get-Content "$root\AGENTS.local.md" -ErrorAction Stop
$ghidra = ($local | Select-String 'Ghidra[^`]*`([^`]+)`').Matches[0].Groups[1].Value
$jdk = ($local | Select-String 'JDK 21: `([^`]+)`').Matches[0].Groups[1].Value
$env:JAVA_HOME = $jdk
# Ghidra refuses a project under a folder whose name starts with a dot (.t3 worktrees): GT5P_GHIDRA_DIR=<folder>.
$proj = if ($env:GT5P_GHIDRA_DIR) { $env:GT5P_GHIDRA_DIR } else { "$root\analysis\ghidra" }
$out = "$proj\out"
New-Item -ItemType Directory -Force $proj, $out | Out-Null
$tgt = Get-Content "$root\config\targets.json" -Raw | ConvertFrom-Json
$name = if (Test-Path "$root\input\target") { (Get-Content "$root\input\target" -TotalCount 1).Trim() } else { "NPUA80075" }
# The entry point's descriptor holds the TOC. Code that uses another (2.x and later link several) needs GT5P_TOC=<hex>.
$b = [IO.File]::ReadAllBytes("$root\input\EMAIN.ELF")
function Get-Be([int]$o, [int]$n) { $v = [uint64]0; for ($i = 0; $i -lt $n; $i++) { $v = $v * 256 + $b[$o + $i] }; $v }
$toc = $env:GT5P_TOC
for ($i = 0; -not $toc -and $i -lt (Get-Be 56 2); $i++) {
    $h = [int](Get-Be 32 8) + 56 * $i; $va = Get-Be ($h + 16) 8; $e = Get-Be 24 8
    if ((Get-Be $h 4) -eq 1 -and $e -ge $va -and $e -lt $va + (Get-Be ($h + 32) 8)) {
        $toc = "0x{0:X8}" -f (Get-Be ([int]((Get-Be ($h + 8) 8) + $e - $va) + 4) 4)
    }
}
"TOC $toc"
$headless = "$ghidra\support\analyzeHeadless.bat"
$elf = "$root\input\EMAIN.ELF"
if (-not (Test-Path "$proj\gt5p_$name.rep")) {
    & $headless $proj "gt5p_$name" -import $elf -noanalysis 2>&1 | Select-String "ERROR|Import succeeded|REPORT" | ForEach-Object { $_.Line }
}
& $headless $proj "gt5p_$name" -process "EMAIN.ELF" -noanalysis -scriptPath "$root\scripts\ghidra" `
    -postScript DecompAt.java $out $toc @Addrs 2>&1 |
    Select-String "wrote |no function|ERROR|Exception" | ForEach-Object { $_.Line -replace '^.*DecompAt.java> ', '' }
