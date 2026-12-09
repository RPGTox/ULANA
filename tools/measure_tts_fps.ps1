# Frame-rate check: the game's average frame rate while ULANA speaks non-stop with the
# "with a game" settings (2 threads) drops by no more than 12 %. PresentMon captures the game idle,
# then while ULANA's headless bench synthesises in a loop.
# Before running: VSync OFF and no frame cap in the game; borderless; stand still in a busy spot;
# elevated PowerShell (PresentMon needs it).
# Usage (repo root, elevated):
#   powershell -ExecutionPolicy Bypass -File tools\measure_tts_fps.ps1 -PresentMon <path to PresentMon-2.6.0-x64.exe>
# (build first: cmake --build --preset bench; the script uses build\bench\dist by default)
param(
  [Parameter(Mandatory = $true)][string]$PresentMon,
  [string]$Preset = "bench",
  [string]$ProcessName = "",  # "" = bg3_dx11.exe or bg3.exe
  [int]$Seconds = 60,
  [int]$StartDelay = 20,
  [double]$MaxDropPct = 12.0
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repo "build\$Preset\dist"
$exe = Join-Path $dist "ULANA.exe"
if (-not (Test-Path $exe)) { throw "Build first: cmake --build --preset $Preset" }
if (-not (Test-Path -LiteralPath $PresentMon)) { throw "PresentMon not found: $PresentMon" }
if ((Split-Path -Leaf $PresentMon) -notmatch '^PresentMon') {
  throw "$PresentMon is not PresentMon (Intel's frame-rate tool, github.com/GameTechDev/PresentMon). Process Monitor (Procmon) is another tool. Expected e.g. PresentMon-2.6.0-x64.exe"
}
if (-not $ProcessName) {
  $p = Get-Process -Name bg3_dx11, bg3 -ErrorAction SilentlyContinue | Select-Object -First 1
  if (-not $p) { throw "Game not running (bg3_dx11.exe / bg3.exe). Start it or pass -ProcessName." }
  $ProcessName = "$($p.ProcessName).exe"
}
$out = Join-Path $dist "user\temp\fps"
New-Item -ItemType Directory -Force $out | Out-Null

function Get-AvgFps([string]$file) {
  $rows = Import-Csv $file
  $col = @("MsBetweenPresents", "FrameTime", "msBetweenPresents") | Where-Object { $rows[0].PSObject.Properties.Name -contains $_ } | Select-Object -First 1
  if (-not $col) { throw "$file has no frame time column" }
  $times = $rows | ForEach-Object { $_.$col } | Where-Object { $_ -and $_ -ne "NA" } | ForEach-Object { [double]$_ }
  return 1000.0 * $times.Count / ($times | Measure-Object -Sum).Sum
}
function Invoke-Capture([string]$file) {
  # PresentMon runs in the background with a hard time limit: it can wait forever when the game
  # presents no frame (game not in front and paused, wrong process, ETW session left by an earlier run).
  if (Test-Path $file) { Remove-Item $file -Force }
  $log = "$file.presentmon.log"
  $pmArgs = @("--process_name", $ProcessName, "--timed", "$Seconds", "--terminate_after_timed", "--stop_existing_session",
            "--output_file", "`"$file`"")
  $pm = Start-Process -FilePath $PresentMon -ArgumentList $pmArgs -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  $deadline = (Get-Date).AddSeconds($Seconds + 20)
  while (-not $pm.HasExited -and (Get-Date) -lt $deadline) {
    Start-Sleep -Seconds 1
    # PresentMon keeps the CSV open: read it shared, and never let the counter stop the capture.
    $rows = 0
    try {
      if (Test-Path $file) {
        $fs = [IO.File]::Open($file, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
        try {
          $buf = New-Object byte[] 65536
          while (($n = $fs.Read($buf, 0, $buf.Length)) -gt 0) { for ($k = 0; $k -lt $n; $k++) { if ($buf[$k] -eq 10) { $rows++ } } }
        } finally { $fs.Dispose() }
        $rows = [Math]::Max(0, $rows - 1)
      }
    } catch { $rows = "?" }
    Write-Host -NoNewline ("`r  {0,3} s, {1} frames captured " -f [int]($Seconds + 20 - ($deadline - (Get-Date)).TotalSeconds), $rows)
  }
  Write-Host ""
  if (-not $pm.HasExited) { Stop-Process -Id $pm.Id -Force; Write-Host "  PresentMon did not stop by itself: stopped (see $log)." }
  if (-not (Test-Path $file) -or (Get-Item $file).Length -lt 1000) {
    $err = if (Test-Path "$log.err") { Get-Content "$log.err" -Raw } else { "" }
    throw "PresentMon captured no frame of $ProcessName. Is PowerShell elevated, and is the game in front and rendering (not paused, not minimized)? $err"
  }
}

# Non-stop speech: many lines, repeated, "game present" = 2 threads.
$voice = (Get-ChildItem (Join-Path $repo "tests\data\audio") -Filter *Default*.wav | Select-Object -First 1).FullName
$items = 1..10 | ForEach-Object { @{ voice = $voice; text = "This is a long line of speech, spoken over and over again while the game runs, to measure its frame rate." } }
$spec = @{ language = "en"; engine = "pocket"; game_present = $true; threads = 0; repeat = 40; write_wavs = $false; items = $items }
$specFile = Join-Path $dist "bench_v3.json"
[IO.File]::WriteAllText($specFile, (ConvertTo-Json $spec -Depth 4), (New-Object Text.UTF8Encoding $false))

Write-Host "Click into the game now and leave it focused; first capture in $StartDelay s." -ForegroundColor Yellow
Start-Sleep -Seconds $StartDelay
Write-Host "Idle capture ($Seconds s)..."
Invoke-Capture (Join-Path $out "idle.csv")
Write-Host "Starting ULANA's speech loop..."
$bench = Start-Process -FilePath $exe -ArgumentList "--tts-bench", "`"$specFile`"" -WorkingDirectory $dist -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 8
Write-Host "Load capture ($Seconds s)..."
Invoke-Capture (Join-Path $out "load.csv")
if (-not $bench.HasExited) { Stop-Process -Id $bench.Id -Force }

$idle = Get-AvgFps (Join-Path $out "idle.csv")
$load = Get-AvgFps (Join-Path $out "load.csv")
$drop = 100.0 * ($idle - $load) / $idle
Write-Host ("Idle {0:N1} FPS, with speech {1:N1} FPS: drop {2:N1} % (limit {3} %)" -f $idle, $load, $drop, $MaxDropPct)
if ($drop -le $MaxDropPct) { Write-Host "PASS" } else { Write-Host "FAIL"; exit 1 }
