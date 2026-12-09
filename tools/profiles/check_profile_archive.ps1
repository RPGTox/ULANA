# Checks for game profile import / export.
# Prints PASS or FAIL with the reasons; exit code 0 = PASS.
#
#   check_profile_archive.ps1 -Archive <file.zip>   V2/V3: an exported archive holds only profile files + manifest,
#                                                   never audio, voices, settings, memories or secrets
#   check_profile_archive.ps1 -Dist <dist folder>   V1: no voices folder / audio under games\, the Skyrim bios
#                                                   attribution file present
#   check_profile_archive.ps1 -Snapshot <folder>    V7 step 1: records a hash of every file (to <folder>.hashes.txt)
#   check_profile_archive.ps1 -Unchanged <folder>   V7 step 2: PASS when every file is byte-identical to the snapshot
param(
  [string]$Archive,
  [string]$Dist,
  [string]$Snapshot,
  [string]$Unchanged
)
$ErrorActionPreference = 'Stop'
$problems = New-Object System.Collections.Generic.List[string]
$audio = @('.wav', '.ogg', '.mp3', '.flac', '.opus', '.m4a')

function Get-Hashes([string]$folder) {
  $root = (Resolve-Path $folder).Path.TrimEnd('\')
  Get-ChildItem -LiteralPath $root -Recurse -File -Force | Sort-Object FullName | ForEach-Object {
    $rel = $_.FullName.Substring($root.Length + 1)
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash, $rel
  }
}

if ($Archive) {
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  $zip = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $Archive).Path)
  try {
    $names = @($zip.Entries | ForEach-Object { $_.FullName })
    $allowed = '^(game\.json|characters\.csv|characters_csv_attribution\.txt|lore\.txt|ulana_profile\.json|prompts/[^/]+\.txt|actions/[^/]+\.json)$'
    foreach ($n in $names) {
      if ($n -notmatch $allowed) { $problems.Add("not a profile file: $n") }
      $ext = [System.IO.Path]::GetExtension($n).ToLowerInvariant()
      if ($audio -contains $ext) { $problems.Add("audio in the archive: $n") }
      if ($n -match '(^|/)(voices|worlds|secrets|lore\.d|character_overrides)(/|$)' -or $n -match 'config\.ini$') {
        $problems.Add("never exported, found: $n")
      }
    }
    if ($names -notcontains 'game.json') { $problems.Add('no game.json') }
    $m = $zip.Entries | Where-Object { $_.FullName -eq 'ulana_profile.json' }
    if (-not $m) { $problems.Add('no ulana_profile.json') } else {
      $r = New-Object System.IO.StreamReader($m.Open())
      try { $j = $r.ReadToEnd() | ConvertFrom-Json } finally { $r.Close() }
      if ($j.kind -ne 'ulana-game-profile') { $problems.Add("manifest kind is '$($j.kind)'") }
      if ($j.format -ne 1) { $problems.Add("manifest format is '$($j.format)'") }
    }
    Write-Host ("{0} entries: {1}" -f $names.Count, ($names -join ', '))
  } finally { $zip.Dispose() }
}

if ($Dist) {
  $games = Join-Path $Dist 'games'
  if (-not (Test-Path $games)) { $problems.Add("no games folder in $Dist") } else {
    Get-ChildItem -LiteralPath $games -Recurse -Directory -Force | Where-Object { $_.Name -ieq 'voices' } |
      ForEach-Object { $problems.Add("voices folder: $($_.FullName)") }
    Get-ChildItem -LiteralPath $games -Recurse -File -Force | Where-Object { $audio -contains $_.Extension.ToLowerInvariant() } |
      ForEach-Object { $problems.Add("audio file: $($_.FullName)") }
    if (-not (Test-Path (Join-Path $games 'skyrim_se\characters_csv_attribution.txt'))) {
      $problems.Add('games\skyrim_se\characters_csv_attribution.txt is missing')
    }
  }
}

if ($Snapshot) {
  $file = (Resolve-Path $Snapshot).Path.TrimEnd('\') + '.hashes.txt'
  Get-Hashes $Snapshot | Set-Content -LiteralPath $file -Encoding UTF8
  Write-Host "Snapshot written: $file"
}

if ($Unchanged) {
  $file = (Resolve-Path $Unchanged).Path.TrimEnd('\') + '.hashes.txt'
  if (-not (Test-Path $file)) { $problems.Add("no snapshot ($file): run -Snapshot first") } else {
    $before = @(Get-Content -LiteralPath $file -Encoding UTF8)
    $now = @(Get-Hashes $Unchanged)
    $diff = Compare-Object $before $now
    foreach ($d in $diff) {
      $side = if ($d.SideIndicator -eq '<=') { 'gone or changed' } else { 'new or changed' }
      $problems.Add("$side`: $($d.InputObject.Substring(66))")
    }
  }
}

if (-not ($Archive -or $Dist -or $Snapshot -or $Unchanged)) {
  Write-Host 'Usage: check_profile_archive.ps1 -Archive <zip> | -Dist <folder> | -Snapshot <folder> | -Unchanged <folder>'
  exit 2
}
if ($Snapshot -and -not ($Archive -or $Dist -or $Unchanged)) { exit 0 }
if ($problems.Count -eq 0) { Write-Host 'PASS' -ForegroundColor Green; exit 0 }
Write-Host 'FAIL' -ForegroundColor Red
$problems | ForEach-Object { Write-Host "  $_" }
exit 1
