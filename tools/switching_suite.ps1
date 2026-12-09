# Switching suite: runs
# every tools\scenarios\switch_*.json several times against the LLM set in the generic game's LLM
# tab of the ULANA in build\<Preset>\dist, then prints the pass rates.
#   PASS when: deterministic checks pass 100 % of the runs, LLM checks >= 95 % overall.
# Usage (repo root):
#   powershell -ExecutionPolicy Bypass -File tools\switching_suite.ps1 -Model llama31-8b [-Runs 5]
# Load the model in KoboldCpp / llama.cpp first; -Model is only a label for the results folders.
param(
  [Parameter(Mandatory = $true)][string]$Model,
  [int]$Runs = 5,
  [string]$Preset = "bench"
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repo "build\$Preset\dist"
$exe = Join-Path $dist "ULANA.exe"
if (-not (Test-Path $exe)) { throw "Build first: cmake --build --preset $Preset ($exe missing)" }
$scenarios = Get-ChildItem (Join-Path $repo "tools\scenarios") -Filter "switch_*.json" | Sort-Object Name
$outRoot = Join-Path $dist "user\scenarios"

$detPass = 0; $detTotal = 0; $llmPass = 0; $llmTotal = 0; $broken = @()
foreach ($s in $scenarios) {
  $started = Get-Date
  Write-Host ("Running {0} ({1} runs)..." -f $s.BaseName, $Runs)
  $arguments = @("--scenario", "`"$($s.FullName)`"", "--runs", $Runs, "--model-tag", $Model)
  $p = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $dist -WindowStyle Hidden -Wait -PassThru
  if ($p.ExitCode -ne 0 -and $p.ExitCode -ne 1) {
    $err = Join-Path $outRoot "last_error.txt"
    $why = if (Test-Path $err) { (Get-Content $err -Raw).Trim() } else { "exit $($p.ExitCode)" }
    Write-Host "  could not run: $why" -ForegroundColor Red
    $broken += $s.BaseName
    continue
  }
  $results = Get-ChildItem $outRoot -Recurse -Filter results.json | Where-Object { $_.LastWriteTime -ge $started } |
    Sort-Object LastWriteTime | Select-Object -Last 1
  if (-not $results) { Write-Host "  no results.json" -ForegroundColor Red; $broken += $s.BaseName; continue }
  $r = Get-Content $results.FullName -Raw -Encoding UTF8 | ConvertFrom-Json
  foreach ($c in $r.checks) {
    if ($c.llm) { $llmPass += $c.passed; $llmTotal += $c.runs } else { $detPass += $c.passed; $detTotal += $c.runs }
    if ($c.passed -lt $c.runs) {
      $kind = if ($c.llm) { "[llm]" } else { "[det]" }
      $detail = if ($c.details.Count -gt 0) { " - " + $c.details[0] } else { "" }
      Write-Host ("  {0} {1} ({2}/{3}){4}" -f $kind, $c.check, $c.passed, $c.runs, $detail) -ForegroundColor Yellow
    }
  }
  $transcript = Join-Path $results.DirectoryName "transcript.md"
  if (Test-Path $transcript) {
    $errors = @(Select-String -Path $transcript -Pattern "ERROR: (.*)$" -Encoding UTF8 | ForEach-Object { $_.Matches[0].Groups[1].Value })
    if ($errors.Count -gt 0) { Write-Host ("  model errors: {0}. First: {1}" -f $errors.Count, $errors[0]) -ForegroundColor Yellow }
  }
  Write-Host "  results: $($results.DirectoryName)"
}

$detRate = if ($detTotal) { 100.0 * $detPass / $detTotal } else { 0 }
$llmRate = if ($llmTotal) { 100.0 * $llmPass / $llmTotal } else { 100 }
Write-Host ""
Write-Host ("Model {0}: deterministic {1}/{2} ({3:N1} %), LLM {4}/{5} ({6:N1} %)" -f $Model, $detPass, $detTotal, $detRate, $llmPass, $llmTotal, $llmRate)
$ok = ($broken.Count -eq 0) -and ($detTotal -gt 0) -and ($detPass -eq $detTotal) -and ($llmRate -ge 95)
if ($broken.Count -gt 0) { Write-Host ("Not run: " + ($broken -join ", ")) -ForegroundColor Red }
if ($ok) { Write-Host "PASS" -ForegroundColor Green; exit 0 } else { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
