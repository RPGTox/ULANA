# Speech recognition accuracy and latency with your own voice.
# Start ULANA (from build\<preset>\dist) first, with the game in front or the STT tab open. The script
# shows 20 English sentences, then 10 French ones (set the Game language / "Language you speak" to
# French in ULANA when it asks). For each one: hold the Talk key (or "Hold to talk"), read it, release.
# The script reads what ULANA recognised from user\logs\client.log, scores the word errors and the
# recognition time.
#   PASS when: >= 18/20 English and >= 8/10 French sentences have at most 1 wrong word in 5
#   (word error rate <= 20 %, no meaning change), and every sentence is recognised <= 2 s after the release.
# Usage (repo root):  powershell -ExecutionPolicy Bypass -File tools\stt_script_check.ps1 [-Preset bench] [-Skip fr]
param([string]$Preset = "bench", [string[]]$Skip = @(), [int]$TimeoutSeconds = 40)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$log = Join-Path $repo "build\$Preset\dist\user\logs\client.log"
if (-not (Test-Path $log)) { throw "Start ULANA first ($log not found)" }

$sets = [ordered]@{
  en = @("Where can I find the blacksmith in this town?", "We should rest here before crossing the mountains.",
         "Tell me more about the war in the north.", "I found this strange amulet in the ruins.",
         "Do you trust the merchant we met yesterday?", "Let us leave before the guards come back.",
         "How long have you lived in this village?", "The bridge was destroyed by the storm last night.",
         "I need a healing potion and a warm meal.", "What do you know about the old temple?",
         "Stay close to me and keep your sword ready.", "Have you ever seen a dragon this close?",
         "My brother went missing three days ago.", "Can you read the map you bought in the city?",
         "We will need horses to reach the coast in time.", "Why did the king close the eastern gate?",
         "I think someone is following us through the forest.", "Give me the key and I will open the door.",
         "The innkeeper said the room is free for tonight.", "Thank you for your help, I will not forget it.")
  fr = @("Ou puis-je trouver le forgeron de cette ville ?", "Nous devrions nous reposer avant de traverser les montagnes.",
         "Parle-moi de la guerre dans le nord.", "J'ai trouve cette amulette dans les ruines.",
         "Est-ce que tu fais confiance au marchand d'hier ?", "Partons avant que les gardes ne reviennent.",
         "Depuis combien de temps vis-tu dans ce village ?", "Le pont a ete detruit par la tempete cette nuit.",
         "J'ai besoin d'une potion de soin et d'un repas chaud.", "Que sais-tu du vieux temple ?")
}
$needed = @{ en = 18; fr = 8 }

function Get-Words([string]$s) {
  $n = $s.ToLowerInvariant().Normalize([Text.NormalizationForm]::FormD)
  $n = -join ($n.ToCharArray() | Where-Object { [Globalization.CharUnicodeInfo]::GetUnicodeCategory($_) -ne 'NonSpacingMark' })
  return @(($n -replace "[^a-z0-9' ]", " ") -split "\s+" | Where-Object { $_ })
}
function Get-Wer([string]$ref, [string]$hyp) {
  $r = Get-Words $ref; $h = Get-Words $hyp
  $d = New-Object 'int[,]' ($r.Count + 1), ($h.Count + 1)
  for ($i = 0; $i -le $r.Count; $i++) { $d[$i, 0] = $i }
  for ($j = 0; $j -le $h.Count; $j++) { $d[0, $j] = $j }
  for ($i = 1; $i -le $r.Count; $i++) { for ($j = 1; $j -le $h.Count; $j++) {
    $c = if ($r[$i - 1] -eq $h[$j - 1]) { 0 } else { 1 }
    $up = $i - 1; $left = $j - 1
    $del = $d[$up, $j] + 1
    $ins = $d[$i, $left] + 1
    $sub = $d[$up, $left] + $c
    $d[$i, $j] = [Math]::Min([Math]::Min($del, $ins), $sub) } }
  return $d[$r.Count, $h.Count] / [Math]::Max(1, $r.Count)
}

$fail = @()
foreach ($lang in $sets.Keys) {
  if ($Skip -contains $lang) { continue }
  Write-Host "`n=== $lang : set ULANA's Game language (or 'Language you speak') to '$lang', then press Enter ===" -ForegroundColor Cyan
  [void](Read-Host)
  $good = 0; $i = 0
  foreach ($s in $sets[$lang]) {
    $i++
    $start = (Get-Content $log -Encoding UTF8).Count
    Write-Host "`n[$i/$($sets[$lang].Count)] Hold Talk and read:" -ForegroundColor Yellow
    Write-Host "    $s"
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds); $line = $null
    while (-not $line -and (Get-Date) -lt $deadline) {
      Start-Sleep -Milliseconds 300
      $line = Get-Content $log -Encoding UTF8 | Select-Object -Skip $start | Where-Object { $_ -match 'recognised ([\d.]+) s in (\d+) ms: "(.*)"' } | Select-Object -First 1
    }
    if (-not $line) { $fail += "$lang $i : nothing recognised"; Write-Host "  (nothing recognised)"; continue }
    [void]($line -match 'recognised ([\d.]+) s in (\d+) ms: "(.*)"')
    $ms = [int]$Matches[2]; $heard = $Matches[3]
    $wer = Get-Wer $s $heard
    $ok = $wer -le 0.2
    if ($ok) { $good++ }
    $latency = $ms + 200  # + the push-to-talk tail after the release
    if ($latency -gt 2000) { $fail += "$lang $i : recognised $latency ms after the release (> 2000)" }
    Write-Host ("  heard: {0}`n  word errors {1:P0}, {2} ms after the release {3}" -f $heard, $wer, $latency, $(if ($ok) { "OK" } else { "MISS" }))
  }
  Write-Host "$lang : $good / $($sets[$lang].Count) sentences without meaning error (need $($needed[$lang]))"
  if ($good -lt $needed[$lang]) { $fail += "$lang : only $good good sentences" }
}
if ($fail.Count -eq 0) { Write-Host "PASS" } else { $fail | ForEach-Object { Write-Host "  $_" }; Write-Host "FAIL"; exit 1 }
