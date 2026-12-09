# Runs one scenario through ULANA's headless runner and prints
# PASS or FAIL (one command). The LLM, profile and settings come from the game's
# config.ini of the ULANA in build\<Preset>\dist (set them in the LLM tab first); the scenario uses
# its own world folder, so real memories are never touched.
# Usage (repo root):
#   powershell -ExecutionPolicy Bypass -File tools\run_scenario.ps1 tools\scenarios\one_on_one.json [-Runs 3] [-ModelTag llama31-8b]
param(
  [Parameter(Mandatory = $true, Position = 0)][string]$Scenario,
  [int]$Runs = 1,
  [string]$ModelTag = "",
  [string]$Preset = "bench"
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repo "build\$Preset\dist"
$exe = Join-Path $dist "ULANA.exe"
if (-not (Test-Path $exe)) { throw "Build first: cmake --build --preset $Preset ($exe missing)" }
$file = (Resolve-Path $Scenario).Path
$scenarios = Join-Path $dist "user\scenarios"

$arguments = @("--scenario", "`"$file`"", "--runs", $Runs)
if ($ModelTag) { $arguments += @("--model-tag", $ModelTag) }
$started = Get-Date
$p = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $dist -WindowStyle Hidden -Wait -PassThru

if ($p.ExitCode -ne 0 -and $p.ExitCode -ne 1) {
  $err = Join-Path $scenarios "last_error.txt"
  $why = if (Test-Path $err) { (Get-Content $err -Raw).Trim() } else { "" }
  if (-not $why) { $why = "see $dist\user\logs" }
  Write-Host "FAIL (the scenario could not run: $why)" -ForegroundColor Red
  exit $p.ExitCode
}

# The newest results folder written by this run.
$results = Get-ChildItem $scenarios -Recurse -Filter results.json | Where-Object { $_.LastWriteTime -ge $started } |
  Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $results) { Write-Host "FAIL (no results.json written)" -ForegroundColor Red; exit 2 }
$r = Get-Content $results.FullName -Raw -Encoding UTF8 | ConvertFrom-Json
Write-Host "Scenario $($r.scenario) - model $($r.model) on $($r.server)"
foreach ($c in $r.checks) {
  $kind = if ($c.llm) { "[llm]" } else { "[det]" }
  $line = "{0} {1} {2} ({3}/{4})" -f ($(if ($c.pass) { "ok  " } else { "FAIL" })), $kind, $c.check, $c.passed, $c.runs
  if (-not $c.pass -and $c.details.Count -gt 0) { $line += " - " + $c.details[0] }
  Write-Host $line -ForegroundColor $(if ($c.pass) { "Gray" } else { "Red" })
}
# Model errors explain most LLM failures (server down, a thinking model that never answers...).
$transcript = Join-Path $results.DirectoryName "transcript.md"
if (Test-Path $transcript) {
  $errors = @(Select-String -Path $transcript -Pattern "ERROR: (.*)$" -Encoding UTF8 | ForEach-Object { $_.Matches[0].Groups[1].Value })
  if ($errors.Count -gt 0) {
    Write-Host ("Model errors: {0} in the transcript. First: {1}" -f $errors.Count, $errors[0]) -ForegroundColor Yellow
  }
}
Write-Host "Results: $($results.DirectoryName)"
if ($p.ExitCode -eq 0) { Write-Host "PASS" -ForegroundColor Green } else { Write-Host "FAIL" -ForegroundColor Red }
exit $p.ExitCode
