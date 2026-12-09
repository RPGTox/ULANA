# Validation checks V1..V9 against the live ULANA: the fake game plays a mod, the script prints
# PASS / FAIL per check. A few checks also ask you what you saw or heard (y / n).
#
# Before: start build\bench\dist\ULANA.exe; select the "Baldur's Gate 3" game in its settings and set its LLM
# (LLM tab) so the NPC can answer. Leave the overlay visible.
#
#   powershell -ExecutionPolicy Bypass -File tools\fake_game\live_checks.ps1            # V1..V9
#   powershell -ExecutionPolicy Bypass -File tools\fake_game\live_checks.ps1 -Only V2,V8
#
# Exit code 0 = every check run passed.
param(
  [string[]]$Only = @(),
  [string]$FakeGame = "$PSScriptRoot\..\..\build\bench\tools\fake_game.exe"
)
$ErrorActionPreference = 'Stop'
$scen = "$PSScriptRoot\scenarios"
if (-not (Test-Path $FakeGame)) { Write-Output "FAIL fake_game not found: $FakeGame (build the bench preset)"; exit 2 }
$FakeGame = (Resolve-Path $FakeGame).Path
if ($env:LLVM_MINGW_ROOT) { $env:PATH = "$env:LLVM_MINGW_ROOT\bin;$env:PATH" }
$ulana = Get-Process -Name ULANA -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $ulana) { Write-Output "FAIL ULANA is not running: start build\bench\dist\ULANA.exe first"; exit 2 }
$buildDir = (Resolve-Path "$PSScriptRoot\..\..\build").Path
if ($ulana.Path -and $ulana.Path -notlike "$buildDir\*") {
  Write-Output "FAIL the running ULANA is $($ulana.Path): live runs only from $buildDir\"; exit 2
}
$bridge = Join-Path $env:LOCALAPPDATA "Larian Studios\Baldur's Gate 3\Script Extender"  # the bg3 profile's transport folder

$results = [ordered]@{}
function Want([string]$v) { return ($Only.Count -eq 0) -or ($Only -contains $v) }
function Ask([string]$question) {
  $a = Read-Host "$question (y/n)"
  return $a -match '^(y|yes|o|oui)$'
}
function Scenario([string]$name, [string[]]$extra = @()) {
  $out = & $FakeGame (Join-Path $scen "$name.json") --quiet @extra 2>&1
  $code = $LASTEXITCODE
  # Write-Host: printed, not part of the function's result (Write-Output would turn it into an array).
  $out | Where-Object { $_ -match '^(FAIL|file bridge:)' } | ForEach-Object { Write-Host "    $_" }
  return [bool]($code -eq 0)
}
function Record([string]$v, [bool]$ok, [string]$what) {
  $results[$v] = $ok
  Write-Output ("{0} {1} - {2}" -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $v, $what)
}
function Wait-Between { Start-Sleep -Seconds 2 }  # the previous fake game's goodbye is handled first

if (Want 'V1') {
  Write-Output "V1: WebSocket: the fake mod connects and adds Gale; he greets you (up to 60 s for the LLM), then 8 s later the conversation ends..."
  $ok = Scenario 'basic' @('--session', 'v1')
  $heard = $ok -and (Ask "V1: did you hear Gale's greeting, with a 'mod connected' notice before it?")
  Record 'V1' ($ok -and $heard) 'WebSocket conversation'
  Wait-Between
}
if (Want 'V2') {
  Write-Output "V2: the same over the file bridge ($bridge)..."
  $ok = Scenario 'basic' @('--session', 'v2', '--file', $bridge)
  $load = Scenario 'file_bridge_load' @('--session', 'v2b', '--file', $bridge)
  Record 'V2' ($ok -and $load) 'file bridge conversation and 10 Hz load (files per second above)'
  Wait-Between
}
if (Want 'V3') {
  Write-Output "V3: Gale and Shadowheart added in one request (a group: nobody greets), then Gale again (answered 'already in')..."
  $ok = Scenario 'add_several' @('--session', 'v3')
  $seen = $ok
  Record 'V3' ($ok -and $seen) 'list add as one step'
  Wait-Between
}
if (Want 'V4') { Write-Output "V4: not here (it needs ULANA closed): run tools\fake_game\kill_runs.ps1" }
if (Want 'V5') {
  Write-Output "V5: Gale greets, then the game stops its heartbeat; about 6 s later ULANA declares it lost (about 15 s in all)..."
  $ok = Scenario 'heartbeat_stop' @('--session', 'v5')
  $seen = $ok -and (Ask "V5: did Gale stop and did ULANA notify 'The game mod was lost'?")
  Record 'V5' ($ok -and $seen) 'game lost after 6 s, then served again'
  Wait-Between
}
if (Want 'V6') {
  Write-Output "V6: the player switches to a member of the group..."
  $ok = Scenario 'switch' @('--session', 'v6')
  Record 'V6' $ok 'swap inside the group, the conversation goes on'
  Wait-Between
}
if (Want 'V7') {
  Write-Output "V7: start a manual conversation now: put the focus on the game window or the desktop, press the"
  Write-Output "    participants hotkey (P for Baldur's Gate 3), type Astarion, press Enter, and wait for his greeting."
  $started = Ask "V7: is the manual conversation with Astarion running?"
  if ($started) {
    $ok = Scenario 'basic' @('--session', 'v7')
    $ended = $ok -and (Ask "V7: did a notice say 'The conversation with Astarion ended: game mod connected' (Gale's own conversation starts right after)?")
    Record 'V7' ($ok -and $ended) 'a mod connecting ends the manual conversation'
  } else {
    Record 'V7' $false 'no manual conversation was started'
  }
  Wait-Between
}
if (Want 'V8') {
  $zip = Join-Path $env:TEMP 'v8_mod_test.zip'
  if (Test-Path $zip) { Remove-Item $zip -Force }
  Compress-Archive -Path "$PSScriptRoot\v8_profile\*" -DestinationPath $zip
  Write-Output "V8: in ULANA's settings window, Game tab: click 'Import game' (next to 'New game'), pick this file:"
  Write-Output "    $zip"
  Write-Output "    then confirm the import. ULANA notifies 'V8 Mod Test imported.'"
  $imported = Ask "V8: was 'V8 Mod Test' imported?"
  if ($imported) {
    Write-Output "V8: the fake mod connects now. Open the Game Mod tab (after Other) and change any value within 3 minutes."
    $ok = Scenario 'mod_settings_change' @('--session', 'v8')
    $tab = $ok -and (Ask "V8: did the Game Mod tab show the event switches (combat, item) and the four mod settings?")
    Record 'V8' ($ok -and $tab) 'Game Mod tab, settings_changed reached the mod'
    Write-Output "    (Remove the 'V8 Mod Test' game afterwards with Remove game if you like.)"
  } else {
    Record 'V8' $false 'profile not imported'
  }
  Wait-Between
}
if (Want 'V9') {
  Write-Output "V9: the game reports exclusive fullscreen twice; watch the overlay's notifications for 5 s..."
  $ok = Scenario 'fullscreen' @('--session', 'v9')
  $once = $ok -and (Ask "V9: did exactly ONE 'exclusive fullscreen' notice show (then 'mod disconnected')?")
  Record 'V9' ($ok -and $once) 'one fullscreen notice per session'
}

$failed = @($results.Keys | Where-Object { -not $results[$_] })
Write-Output ""
if ($failed.Count -eq 0) { Write-Output "PASS live checks: $($results.Keys -join ', ')"; exit 0 }
Write-Output "FAIL live checks: $($failed -join ', ') (protocol log: build\bench\dist\user\logs\protocol.log)"
exit 1
