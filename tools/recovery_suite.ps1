# Recovery suite: runs every tools\scenarios\recovery_*.json once against the
# LLM set in the generic game's LLM tab of the ULANA in build\<Preset>\dist, then prints PASS or FAIL.
#   save-aware trimming, crash with crash recovery off / on, both settings off.
# Usage (repo root):
#   powershell -ExecutionPolicy Bypass -File tools\recovery_suite.ps1
param([string]$Preset = "bench")
$ErrorActionPreference = "Stop"
$runner = Join-Path $PSScriptRoot "run_scenario.ps1"
$scenarios = Get-ChildItem (Join-Path $PSScriptRoot "scenarios") -Filter "recovery_*.json" | Sort-Object Name
$failed = @()
foreach ($s in $scenarios) {
  Write-Host ("== {0}" -f $s.BaseName)
  & powershell -ExecutionPolicy Bypass -File $runner $s.FullName -Preset $Preset | ForEach-Object { Write-Host ("   " + $_) }
  if ($LASTEXITCODE -ne 0) { $failed += $s.BaseName }
}
Write-Host ""
if ($failed.Count -eq 0) { Write-Host "PASS" -ForegroundColor Green; exit 0 }
Write-Host ("FAIL: " + ($failed -join ", ")) -ForegroundColor Red
exit 1
