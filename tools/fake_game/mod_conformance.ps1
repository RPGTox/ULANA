# Mod conformance: a fake ULANA checks every message a mod sends against the protocol's schemas.
# By default the mod is the SDK's minimal example; pass -Mod to check another program, -File for the file bridge.
# Close ULANA first (the fake ULANA takes the same ports).
#
#   powershell -ExecutionPolicy Bypass -File tools\fake_game\mod_conformance.ps1 [-Mod <exe>] [-ModArgs "..."] [-File <transport folder>]
#
# Prints the fake ULANA's PASS / FAIL lines and a final PASS / FAIL; exit code 0 = PASS.
param(
  [string]$Mod = "$PSScriptRoot\..\..\build\bench\sdk\cpp\minimal_mod.exe",
  [string]$ModArgs = "",
  [string]$File = "",
  [int]$Seconds = 30,
  [string]$FakeGame = "$PSScriptRoot\..\..\build\bench\tools\fake_game.exe"
)
$ErrorActionPreference = 'Stop'
foreach ($f in @($Mod, $FakeGame)) {
  if (-not (Test-Path $f)) { Write-Output "FAIL not found: $f (build the bench preset first)"; exit 2 }
}
# The LLVM-MinGW runtime next to the tools when they are run outside the build environment.
if ($env:LLVM_MINGW_ROOT) { $env:PATH = "$env:LLVM_MINGW_ROOT\bin;$env:PATH" }

$log = Join-Path $env:TEMP "ulana_mod_conformance.log"
$fakeArgs = @('--as-ulana', '--quiet', '--seconds', "$Seconds")
$modArgList = @()
if ($ModArgs) { $modArgList += $ModArgs.Split(' ') }
if ($File) {
  New-Item -ItemType Directory -Force $File | Out-Null
  $fakeArgs += @('--file', $File)
  if ($Mod -like '*minimal_mod*') { $modArgList += @('--file', $File) }
}
$fake = Start-Process -FilePath (Resolve-Path $FakeGame).Path -ArgumentList $fakeArgs -PassThru -NoNewWindow -RedirectStandardOutput $log
$null = $fake.Handle
Start-Sleep -Milliseconds 800
$modOk = $true
if ($modArgList.Count -gt 0) {
  $p = Start-Process -FilePath (Resolve-Path $Mod).Path -ArgumentList $modArgList -PassThru -NoNewWindow -Wait
} else {
  $p = Start-Process -FilePath (Resolve-Path $Mod).Path -PassThru -NoNewWindow -Wait
}
if ($p.ExitCode -ne 0) { $modOk = $false }
if (-not $fake.WaitForExit(($Seconds + 5) * 1000)) { Stop-Process -Id $fake.Id -Force }
$lines = Get-Content $log
$lines | Where-Object { $_ -match '^(PASS|FAIL)|^summary' } | ForEach-Object { Write-Output $_ }
$fakeOk = [bool]($lines | Where-Object { $_ -eq 'PASS fake ULANA run' })
if ($fakeOk -and $modOk) { Write-Output "PASS mod conformance"; exit 0 }
if (-not $modOk) { Write-Output "FAIL the mod exited with code $($p.ExitCode)" }
Write-Output "FAIL mod conformance"
exit 1
