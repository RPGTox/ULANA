# Quickstart V1: voice latency with the real engine, through ULANA's headless
# bench mode (ULANA.exe --tts-bench). Two processes: the first starts with an empty voice cache
# (every voice is new), the second must find every voice in the disk cache.
#   PASS when: a new voice is ready in <= 2 s; a prepared voice gives the first sound of a line of
#   up to 15 words in <= 1 s; the second process prepares no voice again.
# Usage (repo root):  powershell -ExecutionPolicy Bypass -File tools\measure_tts.ps1 [-Preset bench] [-Languages en,fr]
param(
  [string]$Preset = "bench",
  [string[]]$Languages = @("en", "fr", "de", "es", "it", "pt", "nl"),
  [int]$Clips = 5
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repo "build\$Preset\dist"
$exe = Join-Path $dist "ULANA.exe"
if (-not (Test-Path $exe)) { throw "Build first: cmake --build --preset $Preset ($exe missing)" }

$voices = Get-ChildItem (Join-Path $repo "tests\data\audio") -Filter *Default*.wav | Select-Object -First $Clips  # Profiles ship no voices
if ($voices.Count -eq 0) { throw "No voice clip in tests\data\audio" }
$lines = @{
  en = @("Hello there, traveller.", "The road to the north is long and cold.", "Watch your step in the old mines, friend.")
  fr = @("Bonjour, voyageur.", "La route vers le nord est longue et froide.", "Attention aux vieilles mines, mon ami.")
  de = @("Hallo, Reisender.", "Der Weg nach Norden ist lang und kalt.", "Pass auf in den alten Minen, Freund.")
  es = @("Hola, viajero.", "El camino al norte es largo y frio.", "Cuidado en las minas viejas, amigo.")
  it = @("Ciao, viaggiatore.", "La strada verso nord e lunga e fredda.", "Attento nelle vecchie miniere, amico.")
  pt = @("Ola, viajante.", "O caminho para o norte e longo e frio.", "Cuidado nas minas antigas, amigo.")
  nl = @("Hallo, reiziger.", "De weg naar het noorden is lang en koud.", "Pas op in de oude mijnen, vriend.")
}
$folders = @{ en = "english"; fr = "french"; de = "german"; es = "spanish"; it = "italian"; pt = "portuguese"; nl = "dutch" }

$cache = Join-Path $dist "user\voice_cache"
if (Test-Path $cache) { Remove-Item -Recurse -Force $cache }

$fail = @()
foreach ($lang in $Languages) {
  if (-not (Test-Path (Join-Path $repo "models\pocket_tts\$($folders[$lang])\tokenizer.model"))) {
    Write-Host "skip $lang (models not installed)"; continue
  }
  $items = @()
  foreach ($v in $voices) { foreach ($t in $lines[$lang]) { $items += @{ voice = $v.FullName; text = $t } } }
  $spec = @{ language = $lang; engine = "pocket"; threads = 0; game_present = $false; repeat = 2; write_wavs = $false; items = $items }
  $specFile = Join-Path $dist "bench_v1_$lang.json"
  [IO.File]::WriteAllText($specFile, (ConvertTo-Json $spec -Depth 4), (New-Object Text.UTF8Encoding $false))
  foreach ($pass in 1, 2) {
    $p = Start-Process -FilePath $exe -ArgumentList "--tts-bench", "`"$specFile`"" -WorkingDirectory $dist -Wait -PassThru
    if ($p.ExitCode -ne 0) { $fail += "$lang pass $pass : bench exit code $($p.ExitCode)"; continue }
    $rows = Import-Csv (Join-Path $dist "user\bench\results.csv")
    foreach ($r in $rows) {
      $words = ($r.chars -as [int]) / 6
      if ($r.prepared_now -eq "1") {
        if ($pass -eq 2) { $fail += "$lang : voice $($r.voice) prepared again in the second process" }
        if ([double]$r.prepare_ms -gt 2000) { $fail += "$lang : new voice $($r.voice) ready in $($r.prepare_ms) ms (> 2000)" }
      } elseif ([double]$r.first_sound_ms -gt 1000 -and $words -le 15) {
        $fail += "$lang : first sound $($r.first_sound_ms) ms (> 1000) for '$($r.voice)'"
      }
    }
    $new = ($rows | Where-Object { $_.prepared_now -eq "1" } | Measure-Object -Property prepare_ms -Maximum).Maximum
    $first = ($rows | Where-Object { $_.prepared_now -eq "0" } | Measure-Object -Property first_sound_ms -Maximum).Maximum
    Write-Host ("{0} pass {1}: new voice max {2} ms, prepared voice first sound max {3} ms" -f $lang, $pass, $new, $first)
  }
}
if ($fail.Count -eq 0) { Write-Host "PASS" } else { $fail | ForEach-Object { Write-Host "  $_" }; Write-Host "FAIL"; exit 1 }
