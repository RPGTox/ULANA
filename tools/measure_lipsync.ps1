# Phoneme timing speed with the real voice engines, through tools/lipsync_bench.
# Speaks lines of 1 to 30 s with Pocket TTS and Qwen3-TTS (those installed), aligns each clip with the English aligner
# data, prints p50 / p95 / max of "clip complete -> timings complete", alone and while another line is synthesized.
#   PASS when: p95 <= 80 ms and max <= 150 ms for lines up to 15 s, during synthesis.
# Usage (repo root):  powershell -ExecutionPolicy Bypass -File tools\measure_lipsync.ps1 [-Preset bench] [-Models <dir>] [-Runs 20]
param(
  [string]$Preset = "bench",
  [string]$Models = "",
  [int]$Runs = 20,
  [string]$Engine = ""
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$bench = Join-Path $repo "build\$Preset\tools\lipsync_bench.exe"
if (-not (Test-Path $bench)) { throw "Build first: cmake --build --preset $Preset --target lipsync_bench ($bench missing)" }
if (-not $Models) {
  foreach ($m in @((Join-Path $repo "models"), (Join-Path $repo "build\release\dist\models"))) {
    if (Test-Path (Join-Path $m "pocket_tts")) { $Models = $m; break }
  }
}
if (-not $Models) { throw "No models folder found: pass -Models <folder holding pocket_tts / qwen3_tts>" }
$out = Join-Path $repo "build\$Preset\lipsync_bench_out"
$benchArgs = @("--models", $Models, "--runs", $Runs, "--out", $out)
if ($Engine) { $benchArgs += @("--engine", $Engine) }
# Only the result lines (the engines print their own load / timing details).
$ErrorActionPreference = "Continue"  # the engines write to stderr: not an error here
& $bench @benchArgs 2>$null | Where-Object { $_ -match '^(== |line |[0-9a-z]+ +[0-9.]+ |files in |timing target|.*FAILED)' }
$code = $LASTEXITCODE
Write-Output ""
if ($code -eq 0) { Write-Output "PASS timing target (files in $out)" } else { Write-Output "FAIL timing target (exit $code)" }
exit $code
