# Packs out\Bloodify into out\release: a zip, an installer, and the checksum of each. After build.ps1:
#   powershell -ExecutionPolicy Bypass -File app\bloodify\release.ps1
# The installer needs Inno Setup 6; $env:ISCC says where its ISCC.exe is when it is not in its usual place.
$ErrorActionPreference = 'Stop'
Set-Location "$PSScriptRoot\..\.."
$version = [regex]::Match([IO.File]::ReadAllText("$PWD\app\bloodify\win\bloodify.c"), '#define VERSION "([^"]+)"').Groups[1].Value
$mac = [regex]::Match([IO.File]::ReadAllText("$PWD\app\bloodify\build.sh"), 'version=([0-9.]+)').Groups[1].Value
if (-not $version -or $version -ne $mac) { throw "win/bloodify.c says $version, build.sh says $mac" }
$iscc = @($env:ISCC, "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 is missing.' }

$to = 'out\release'; $name = "Bloodify-$version-windows-x86_64"
New-Item -ItemType Directory -Force $to | Out-Null
Compress-Archive -Force out\Bloodify "$to\$name.zip"
& $iscc /Qp "/DVersion=$version" app\bloodify\win\setup.iss
if ($LASTEXITCODE) { exit 1 }
foreach ($f in "$name.zip", "$name-setup.exe") {
    $hash = -join ([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes("$PWD\$to\$f")) | ForEach-Object { $_.ToString('x2') })
    [IO.File]::WriteAllText("$PWD\$to\$f.sha256", "$hash  $f`n")
    "$to\$f  {0:N1} MB" -f ((Get-Item "$to\$f").Length / 1MB)
}
