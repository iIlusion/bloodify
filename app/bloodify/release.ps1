# Packs out\Bloodify into out\release: a zip, an installer, and the checksum of each. After build.ps1:
#   powershell -ExecutionPolicy Bypass -File app\bloodify\release.ps1
# The installer needs NSIS 3; $env:MAKENSIS says where its makensis.exe is when it is not in its usual place.
$ErrorActionPreference = 'Stop'
Set-Location "$PSScriptRoot\..\.."
$version = [regex]::Match([IO.File]::ReadAllText("$PWD\app\bloodify\win\bloodify.c"), '#define VERSION "([^"]+)"').Groups[1].Value
$mac = [regex]::Match([IO.File]::ReadAllText("$PWD\app\bloodify\build.sh"), 'version=([0-9.]+)').Groups[1].Value
if (-not $version -or $version -ne $mac) { throw "win/bloodify.c says $version, build.sh says $mac" }
$built = (Get-Item -LiteralPath 'out\Bloodify\Bloodify.exe').VersionInfo.FileVersion
if ($built -ne $version) { throw "Bloodify.exe says $built, expected $version. Check programs/package.blood and run build.ps1 again." }
$nsis = @($env:MAKENSIS, "${env:ProgramFiles(x86)}\NSIS\makensis.exe") | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $nsis) { throw 'NSIS 3 is missing.' }

$to = 'out\release'; $name = "Bloodify-$version-windows-x86_64"
New-Item -ItemType Directory -Force $to | Out-Null
# Standard Deflate, with more time spent finding matches when 7-Zip is available.
# Always start with an empty archive, so files removed by an upgrade stay removed.
$zip = Get-Command 7z.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($zip) {
    $temp = Join-Path (Resolve-Path -LiteralPath $to).Path ([IO.Path]::GetRandomFileName() + '.zip')
    try {
        # Match Compress-Archive's root, including on versions that retain "out".
        Push-Location -LiteralPath out
        try {
            & $zip.Source a -tzip -mm=Deflate -mx=9 -mpass=15 -mfb=258 -mtc=off $temp Bloodify | Out-Null
            if ($LASTEXITCODE) { throw '7-Zip could not create the package.' }
        } finally {
            Pop-Location
        }
        Move-Item -LiteralPath $temp -Destination "$to\$name.zip" -Force
    } finally {
        if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Force }
    }
} else {
    Compress-Archive -Force out\Bloodify "$to\$name.zip"
}
& $nsis /V2 /WX /INPUTCHARSET UTF8 "/DVERSION=$version" app\bloodify\win\setup.nsi
if ($LASTEXITCODE) { exit 1 }
foreach ($f in "$name.zip", "$name-setup.exe") {
    $hash = -join ([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes("$PWD\$to\$f")) | ForEach-Object { $_.ToString('x2') })
    [IO.File]::WriteAllText("$PWD\$to\$f.sha256", "$hash  $f`n")
    "$to\$f  {0:N1} MB" -f ((Get-Item "$to\$f").Length / 1MB)
}
