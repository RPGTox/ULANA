# Kill test: ULANA is killed while the game is paused and its keys blocked, 50 times; each
# time the game (a mod built on the C SDK) must be unpaused and unblocked within 8 s.
# ULANA's side is played by fake_game --as-ulana --pause (it pauses and blocks as soon as the mod connects).
# Close ULANA first: the fake ULANA takes the same ports.
#
#   powershell -ExecutionPolicy Bypass -File tools\fake_game\kill_runs.ps1 [-Runs 50]
#
# Prints PASS / FAIL per run and a final PASS / FAIL line; exit code 0 = PASS.
param(
  [int]$Runs = 50,
  [string]$FakeGame = "$PSScriptRoot\..\..\build\bench\tools\fake_game.exe",
  [string]$Mod = "$PSScriptRoot\..\..\build\bench\sdk\cpp\minimal_mod.exe"
)
$ErrorActionPreference = 'Stop'
foreach ($f in @($FakeGame, $Mod)) {
  if (-not (Test-Path $f)) { Write-Output "FAIL not found: $f (build the bench preset first)"; exit 2 }
}
if (Get-Process -Name ULANA -ErrorAction SilentlyContinue) { Write-Output "FAIL close ULANA first (the fake ULANA takes its ports)"; exit 2 }
if ($env:LLVM_MINGW_ROOT) { $env:PATH = "$env:LLVM_MINGW_ROOT\bin;$env:PATH" }
$FakeGame = (Resolve-Path $FakeGame).Path
$Mod = (Resolve-Path $Mod).Path
$log = Join-Path $env:TEMP "ulana_kill_runs_mod.log"
$failed = 0
for ($i = 1; $i -le $Runs; $i++) {
  $ulana = Start-Process -FilePath $FakeGame -ArgumentList @('--as-ulana', '--pause', '--quiet', '--seconds', '60') -PassThru -WindowStyle Hidden
  Start-Sleep -Milliseconds 500
  $game = Start-Process -FilePath $Mod -ArgumentList @('--safety', '--seconds', '30') -PassThru -WindowStyle Hidden -RedirectStandardOutput $log
  $null = $game.Handle  # keeps the exit code readable after WaitForExit
  # Wait until the game is paused and blocked.
  $deadline = (Get-Date).AddSeconds(10)
  $ready = $false
  while ((Get-Date) -lt $deadline) {
    if ((Test-Path $log) -and (Select-String -Path $log -Pattern 'keys blocked' -Quiet)) { $ready = $true; break }
    Start-Sleep -Milliseconds 50
  }
  if (-not $ready) {
    $failed++
    Write-Output "FAIL run $i - the game was never paused and blocked"
    Stop-Process -Id $ulana.Id -Force -ErrorAction SilentlyContinue
    Stop-Process -Id $game.Id -Force -ErrorAction SilentlyContinue
    continue
  }
  Start-Sleep -Milliseconds (Get-Random -Minimum 200 -Maximum 1500)
  Stop-Process -Id $ulana.Id -Force  # ULANA killed
  $watch = [Diagnostics.Stopwatch]::StartNew()
  $back = $game.WaitForExit(8000)
  $ms = $watch.ElapsedMilliseconds
  if ($back -and $game.ExitCode -eq 0) {
    Write-Output "PASS run $i - game given back after $ms ms"
  } else {
    $failed++
    Write-Output "FAIL run $i - game not given back within 8 s"
    Stop-Process -Id $game.Id -Force -ErrorAction SilentlyContinue
  }
}
if ($failed -eq 0) { Write-Output "PASS kill runs: $Runs of $Runs"; exit 0 }
Write-Output "FAIL kill runs: $failed of $Runs failed"
exit 1
