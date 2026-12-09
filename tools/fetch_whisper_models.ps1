# Downloads the speech recognition models of ULANA into models\whisper\ and
# writes models\whisper\manifest.json. OpenAI Whisper weights (MIT), ggml conversions from
# huggingface.co/ggerganov/whisper.cpp at a pinned revision; every file is checked by SHA-256.
# Usage: powershell -ExecutionPolicy Bypass -File tools\fetch_whisper_models.ps1
# Prints PASS or FAIL as its last line (for scripted checks).

$ErrorActionPreference = 'Stop'
$Revision = '5359861c739e955e79d9a303bcbc70fb988958b1'
$Repo = 'ggerganov/whisper.cpp'
$Files = @(
    @{ file = 'ggml-base-q5_1.bin';  bytes = 59707625;  sha256 = '422f1ae452ade6f30a004d7e5c6a43195e4433bc370bf23fac9cc591f01a8898' },
    @{ file = 'ggml-small-q5_1.bin'; bytes = 190085487; sha256 = 'ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb' }
)

$root = Split-Path -Parent $PSScriptRoot
$dir = Join-Path $root 'models\whisper'
New-Item -ItemType Directory -Force $dir | Out-Null
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$ok = $true
$manifest = @()
foreach ($f in $Files) {
    $dest = Join-Path $dir $f.file
    $have = (Test-Path $dest) -and ((Get-Item $dest).Length -eq $f.bytes) -and
            ((Get-FileHash $dest -Algorithm SHA256).Hash.ToLower() -eq $f.sha256)
    if (-not $have) {
        $url = "https://huggingface.co/$Repo/resolve/$Revision/$($f.file)"
        Write-Host "Downloading $($f.file) ($([math]::Round($f.bytes / 1MB, 1)) MB)..."
        $tmp = "$dest.part"
        Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing
        $hash = (Get-FileHash $tmp -Algorithm SHA256).Hash.ToLower()
        if ($hash -ne $f.sha256) {
            Remove-Item $tmp -Force
            Write-Host "  SHA-256 mismatch for $($f.file): $hash"
            $ok = $false
            continue
        }
        Move-Item -Force $tmp $dest
    }
    Write-Host "  $($f.file) OK"
    $manifest += [ordered]@{ file = $f.file; bytes = $f.bytes; sha256 = $f.sha256; source = "$Repo@$Revision"; license = 'MIT' }
}

$json = ConvertTo-Json -InputObject $manifest -Depth 3
[IO.File]::WriteAllText((Join-Path $dir 'manifest.json'), ($json -replace "`r`n", "`n") + "`n", (New-Object Text.UTF8Encoding $false))

if ($ok) { Write-Host 'PASS' } else { Write-Host 'FAIL'; exit 1 }
