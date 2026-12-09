# Loudness check: the same line spoken by every shipped voice (up to 10) comes
# out within 2 dB of the loudness target (-18 dBFS RMS on the speech frames). Writes the WAVs to
# build\<preset>\dist\user\bench\ for the listening part (no cut syllable, no stray word).
# Usage (repo root):  powershell -ExecutionPolicy Bypass -File tools\loudness_check.ps1 [-Preset bench]
param([string]$Preset = "bench", [double]$Target = -18.0, [double]$Tolerance = 2.0)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repo "build\$Preset\dist"
$exe = Join-Path $dist "ULANA.exe"
if (-not (Test-Path $exe)) { throw "Build first: cmake --build --preset $Preset" }
$voices = @()
$voices += Get-ChildItem (Join-Path $repo "tests\data\audio") -Filter *Default*.wav  # Profiles ship no voices
$voices = $voices | Select-Object -First 10
if ($voices.Count -lt 2) { throw "Need at least 2 voice clips in tests\data\audio" }
$items = @($voices | ForEach-Object { @{ voice = $_.FullName; text = "We should rest here tonight; the pass will be easier to cross in the morning." } })
$spec = @{ language = "en"; engine = "pocket"; repeat = 1; items = $items }
$specFile = Join-Path $dist "bench_v2.json"
[IO.File]::WriteAllText($specFile, (ConvertTo-Json $spec -Depth 4), (New-Object Text.UTF8Encoding $false))
$p = Start-Process -FilePath $exe -ArgumentList "--tts-bench", "`"$specFile`"" -WorkingDirectory $dist -Wait -PassThru
if ($p.ExitCode -ne 0) { Write-Host "bench failed (exit $($p.ExitCode))"; Write-Host "FAIL"; exit 1 }
$rows = Import-Csv (Join-Path $dist "user\bench\results.csv")
$bad = @()
foreach ($r in $rows) {
  $db = [double]$r.rms_db
  Write-Host ("{0,-24} {1,7:N2} dB" -f $r.voice, $db)
  if ([math]::Abs($db - $Target) -gt $Tolerance) { $bad += "$($r.voice): $db dB" }
}
Write-Host "Listen to the WAVs in $dist\user\bench (cut syllables, stray words at the end)."
if ($bad.Count -eq 0) { Write-Host "PASS" } else { $bad | ForEach-Object { Write-Host "  $_" }; Write-Host "FAIL"; exit 1 }
