# Idle cost of a running ULANA (target: < 1 % CPU and < 1 % GPU while idle).
# Read-only: samples the ULANA process's CPU time and its "GPU Engine" performance counters.
# No administrator rights needed. Developer / validation tool.
#
# Usage (ULANA running, attached to the game, game paused in a menu, nobody touching anything):
#   .\tools\measure_idle.ps1 [-Seconds 60]

param([int]$Seconds = 60)

$p = Get-Process ULANA -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { throw "ULANA is not running." }
$cores = [Environment]::ProcessorCount
$gpuPath = "\GPU Engine(pid_$($p.Id)_*)\Utilization Percentage"

Write-Host "Measuring ULANA (pid $($p.Id)) for $Seconds s; do not touch the mouse or keyboard..."
$cpu0 = $p.TotalProcessorTime
$t0 = [Diagnostics.Stopwatch]::StartNew()
$gpuSamples = @()
for ($i = 0; $i -lt $Seconds; $i++) {
  try {
    $s = Get-Counter -Counter $gpuPath -SampleInterval 1 -MaxSamples 1 -ErrorAction Stop
    $gpuSamples += ($s.CounterSamples | Measure-Object -Property CookedValue -Sum).Sum
  } catch {
    Start-Sleep -Seconds 1  # no GPU engine instance yet for this process: counts as 0
    $gpuSamples += 0
  }
}
$p.Refresh()
$elapsed = $t0.Elapsed.TotalSeconds
$cpuPct = 100.0 * ($p.TotalProcessorTime - $cpu0).TotalSeconds / ($elapsed * $cores)
$gpuPct = ($gpuSamples | Measure-Object -Average).Average

$ok = ($cpuPct -lt 1.0) -and ($gpuPct -lt 1.0)
Write-Host ("CPU: {0:N3} %   GPU: {1:N3} %   over {2:N0} s ({3} logical cores)" -f $cpuPct, $gpuPct, $elapsed, $cores)
Write-Host $(if ($ok) { "PASS (both under 1 %)" } else { "FAIL (target: both under 1 %)" }) -ForegroundColor $(if ($ok) { "Green" } else { "Red" })
