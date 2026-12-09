# Portability check of ULANA under Process Monitor: nothing may be
# written outside the ULANA folder except explained Windows / GPU-driver writes.
#
# 1. Copies the built dist folder to a fresh test folder (default: a non-ASCII path with a space).
# 2. Starts Process Monitor headless with procmon_filter.pmc (ULANA.exe x write operations).
# 3. Starts ULANA.exe from the test folder. YOU then use ULANA (tray menu, settings,
#    overlay, text box) and quit ULANA from its tray menu. The capture ends when ULANA exits or
#    after -Minutes.
# 4. Exports the capture to CSV and runs check_procmon.py (report: portability_report.md).
#
# Needs: an ELEVATED PowerShell (Procmon loads a driver), Process Monitor (Procmon64.exe) and a
# Python 3. Developer tool only. Procmon remembers the last configuration: re-import your own
# filter afterwards if needed.
#
# Usage:
#   .\tools\portability\run_procmon.ps1 -Procmon <path to Procmon64.exe> `
#       [-Dist build\bench\dist] [-Target "<repo>\build\portability\Élodie test"] [-Minutes 10] [-Label ULANA]
#       [-ExtraRoot <transport folder>]...
#
# -Dist defaults to the most recently built dist folder. -ExtraRoot (repeatable) names a folder
# where writes are allowed: a transport folder the game profile in use declares.
#
# The target is inside build\ (the antivirus exclusion), and models\ (20 GB) is not copied: the
# test folder gets its own junction to the repository's models\ (writes through it are still
# reported, since they land outside the test folder). Report: the -Results folder
# (default: build\portability\results).
# -NoModels makes a copy without models, so the downloads and conversions done during the capture
# write inside it.

param(
  [Parameter(Mandatory = $true)][string]$Procmon,
  [string]$Dist = "",
  [string]$Target = "",
  [int]$Minutes = 10,
  [string]$Label = "ULANA",
  [string]$Python = "python",
  [string]$Results = "",
  [string[]]$ExtraRoot = @(),
  [switch]$NoModels
)

$ErrorActionPreference = "Stop"
$Procmon = (($Procmon -split "`r?`n")[0]).Trim().Trim('"', "'")
if (-not (Test-Path -LiteralPath $Procmon)) { throw "Process Monitor not found: $Procmon" }
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
  [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { throw "Run this PowerShell as administrator (Process Monitor loads a driver)." }

$repo = Resolve-Path "$PSScriptRoot\..\.."
if (-not $Target) { $Target = Join-Path $repo "build\portability\$([char]0x00C9)lodie test" }
if (-not $Results) { $Results = Join-Path $repo "build\portability\results" }
New-Item -ItemType Directory -Force -Path $Results | Out-Null
if (-not $Dist) {
  $Dist = @("build\bench\dist", "build\release\dist", "build\debug\dist", "build\tests\dist") | ForEach-Object { Join-Path $repo $_ } |
          Where-Object { Test-Path (Join-Path $_ "ULANA.exe") } |
          Sort-Object { (Get-Item (Join-Path $_ "ULANA.exe")).LastWriteTime } -Descending | Select-Object -First 1
}
if (-not $Dist -or -not (Test-Path (Join-Path $Dist "ULANA.exe"))) { throw "No built dist folder with ULANA.exe; build first." }
if (Get-Process ULANA -ErrorAction SilentlyContinue) { throw "ULANA is already running: quit it first." }

# Removes a junction or symbolic link itself, never what it points to (Windows PowerShell 5.1's
# Remove-Item -Recurse can follow a junction and delete the target's contents).
function Remove-Link([string]$path) {
  $item = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
  if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { cmd /c rmdir "`"$path`"" | Out-Null }
}

# Fresh copy (portable folder, nothing from earlier runs).
if (Test-Path -LiteralPath $Target) {
  Get-ChildItem -LiteralPath $Target -Force -Recurse -Attributes ReparsePoint -ErrorAction SilentlyContinue |
      ForEach-Object { Remove-Link $_.FullName }
  Remove-Item -LiteralPath $Target -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $Target | Out-Null
Get-ChildItem -LiteralPath $Dist -Force | Where-Object { $_.Name -notin @("models", "user") } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $Target -Recurse }
if (-not $NoModels) {
  $models = (Get-Item -LiteralPath (Join-Path $Dist "models") -Force)
  $modelsTarget = if ($models.Attributes -band [IO.FileAttributes]::ReparsePoint) { $models.Target | Select-Object -First 1 } else { $models.FullName }
  cmd /c mklink /J "`"$(Join-Path $Target 'models')`"" "`"$modelsTarget`"" | Out-Null
  if (-not (Test-Path (Join-Path $Target "models\pocket_tts"))) { throw "models junction failed ($modelsTarget)" }
}

$pmc = Join-Path $PSScriptRoot "procmon_filter.pmc"
$results = $Results
$work = Join-Path $repo "build\procmon_captures\$(Get-Date -Format yyyyMMdd-HHmm)"
New-Item -ItemType Directory -Force $work | Out-Null
$pml = Join-Path $work "$Label.pml"
$csv = Join-Path $work "$Label.csv"

Write-Host "Starting Process Monitor..." -ForegroundColor Cyan
Start-Process $Procmon -ArgumentList "/AcceptEula", "/Quiet", "/Minimized", "/LoadConfig", "`"$pmc`"", "/BackingFile", "`"$pml`""
Start-Sleep 5

$exe = Join-Path $Target "ULANA.exe"
$p = Start-Process -FilePath $exe -WorkingDirectory $Target -PassThru
Write-Host "ULANA started from $Target" -ForegroundColor Green
Write-Host "Now use ULANA (tray menu, settings, overlay, text box), then Quit ULANA from its tray menu."
Write-Host "Waiting up to $Minutes minute(s)..."
if (-not $p.WaitForExit($Minutes * 60 * 1000)) {
  Write-Warning "ULANA still running after $Minutes minute(s): stopping it (unclean exit)."
  Stop-Process -Id $p.Id -Force
}
Start-Sleep 2
Start-Process $Procmon -ArgumentList "/Terminate" -Wait
Start-Process $Procmon -ArgumentList "/OpenLog", "`"$pml`"", "/LoadConfig", "`"$pmc`"", "/SaveAs", "`"$csv`"" -Wait
if (-not (Test-Path $csv)) { throw "Process Monitor did not export $csv" }

$extraArgs = @($ExtraRoot | Where-Object { $_ } | ForEach-Object { "--extra-root"; $_ })
& $Python -I (Join-Path $PSScriptRoot "check_procmon.py") --csv $csv --root $Target --process ULANA.exe --label $Label `
    --log (Join-Path $Target "user\logs\client.log") --results $results @extraArgs
$code = $LASTEXITCODE
Write-Host ""
Write-Host $(if ($code -eq 0) { "PASS: nothing written outside the ULANA folder (explained writes listed in the report)." }
             else { "DEFECTS found: see the report." }) -ForegroundColor $(if ($code -eq 0) { "Green" } else { "Red" })
Write-Host "Report: $results\portability_report.md   Capture: $work"
exit $code
