# Model check: every installed model file has the SHA-256 the catalog expects, i.e. the
# downloaded and converted models are byte-identical to the reference files. Prints PASS or FAIL.
# Usage: powershell -ExecutionPolicy Bypass -File tools\models\check_models.ps1 [-Root <ULANA folder>]
param([string]$Root = (Join-Path $PSScriptRoot "..\.."))

$ErrorActionPreference = "Stop"
$Root = (Resolve-Path $Root).Path
$catalogFile = Join-Path $Root "model_recipes\catalog.json"
if (-not (Test-Path $catalogFile)) { Write-Host "FAIL: no model_recipes\catalog.json in $Root"; exit 1 }
$catalog = Get-Content $catalogFile -Raw -Encoding UTF8 | ConvertFrom-Json
$models = Join-Path $Root "models"

$checked = 0; $bad = @(); $installed = @(); $partial = @()
foreach ($m in $catalog.models) {
  foreach ($vp in $m.variants.PSObject.Properties) {
    $outs = @($vp.Value.outputs)
    $present = @($outs | Where-Object { Test-Path (Join-Path $models ($_.path -replace '/', '\')) })
    if ($present.Count -eq 0) { continue }
    if ($present.Count -lt $outs.Count) { $partial += "$($m.id) [$($vp.Name)]: $($present.Count) of $($outs.Count) files" }
    foreach ($o in $present) {
      $f = Join-Path $models ($o.path -replace '/', '\')
      Write-Host -NoNewline "."
      $h = (Get-FileHash $f -Algorithm SHA256).Hash.ToLower()
      $checked++
      if ($h -ne $o.sha256) { $bad += "$($o.path) (got $h)" }
    }
    if ($present.Count -eq $outs.Count) { $installed += "$($m.id) [$($vp.Name)]" }
  }
}
Write-Host ""
Write-Host "Installed: $($installed -join ', ')"
foreach ($p in $partial) { Write-Host "Incomplete: $p" }
if ($checked -eq 0) { Write-Host "FAIL: no model is installed in $models"; exit 1 }
if ($bad.Count -gt 0) {
  foreach ($b in $bad) { Write-Host "  differs: $b" }
  Write-Host "FAIL: $($bad.Count) of $checked files differ from the catalog"
  exit 1
}
Write-Host "PASS: $checked files, all identical to the catalog"
exit 0
