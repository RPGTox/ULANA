# Read-only folder check: ULANA must
# show "ULANA cannot start" and write nothing when it cannot create its user folder.
#
# Run from a NORMAL (not administrator) PowerShell, with no ULANA running. The script copies dist
# to build\ro_test WITHOUT a user\ folder (an existing user\ stays writable and ULANA then runs
# normally, which is correct), denies creating files/folders there, starts ULANA, checks for the
# message box, then restores the permissions and deletes the copy.
#
# Usage: .\tools\test_readonly.ps1 [-Dist build\release\dist]

param([string]$Dist = "")

$ErrorActionPreference = "Stop"
$repo = Resolve-Path "$PSScriptRoot\.."
if (-not $Dist) { $Dist = Join-Path $repo "build\release\dist" }
if (-not (Test-Path (Join-Path $Dist "ULANA.exe"))) { throw "No ULANA.exe in ${Dist}: build first." }
if (Get-Process ULANA -ErrorAction SilentlyContinue) { throw "ULANA is running: quit it from its tray icon first (a second start hands over to it)." }
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
  [Security.Principal.WindowsBuiltInRole]::Administrator)
if ($admin) { Write-Warning "This PowerShell is elevated: run it from a normal one for a meaningful test." }

$t = Join-Path $repo "build\ro_test"
if (Test-Path $t) { icacls $t /remove:d "$env:USERNAME" | Out-Null; Remove-Item -Recurse -Force $t }
Copy-Item $Dist $t -Recurse
Remove-Item -Recurse -Force (Join-Path $t "user") -ErrorAction SilentlyContinue

Add-Type @"
using System; using System.Runtime.InteropServices;
public static class RoCheck { [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t); }
"@

icacls $t /deny "${env:USERNAME}:(WD,AD)" | Out-Null
try {
  $p = Start-Process (Join-Path $t "ULANA.exe") -PassThru
  Start-Sleep 4
  $box = [RoCheck]::FindWindowW([NullString]::Value, "ULANA cannot start") -ne [IntPtr]::Zero
  $userCreated = Test-Path (Join-Path $t "user")
  Write-Host "Message box 'ULANA cannot start' shown: $box"
  Write-Host "user\ folder created: $userCreated"
  if ($box) {
    Write-Host "Close the message box (OK) to see the exit code..."
    $p.WaitForExit()
    Write-Host "Exit code: $($p.ExitCode) (expected 2)"
  } else {
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
  }
  $ok = $box -and -not $userCreated -and $p.ExitCode -eq 2
  Write-Host $(if ($ok) { "PASS" } else { "FAIL" }) -ForegroundColor $(if ($ok) { "Green" } else { "Red" })
} finally {
  icacls $t /remove:d "$env:USERNAME" | Out-Null
  Remove-Item -Recurse -Force $t -ErrorAction SilentlyContinue
}
