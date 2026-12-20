# Downloads the firmware of the Xbox wireless adapter from Windows Update
# and extracts it (Windows version of install/firmware.sh). The firmware is
# Microsoft's: it is not part of this repository and can't be redistributed.
#
#   .\get-firmware.ps1 [-Output .\FW_ACC_00U.bin] [-AcceptTerms]
#
# Then install it with:  .\install.ps1 -Device <ip>:5555 -Firmware .\FW_ACC_00U.bin
param(
    [string]$Output = (Join-Path (Get-Location) 'FW_ACC_00U.bin'),
    [switch]$AcceptTerms
)
$ErrorActionPreference = 'Stop'

$url = 'http://download.windowsupdate.com/c/msdownload/update/driver/drvs/2017/07/1cd6a87c-623f-4407-a52d-c31be49e925c_e19f60808bdcbfbd3c3df6be3e71ffc52e43261e.cab'
$sum = '48084d9fa53b9bb04358f3bb127b7495dc8f7bb0b3ca1437bd24ef2b6eabdf66'
$terms = 'https://www.microsoft.com/en-us/legal/terms-of-use'

if (-not $AcceptTerms) {
    Write-Host "The firmware is distributed under the Microsoft Terms of Use:"
    Write-Host $terms
    $answer = Read-Host 'Do you accept the terms of the agreement? [y/N]'
    if ($answer -notmatch '^(y|yes)$') { throw 'You must agree with the terms in order to continue.' }
}

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("xow-fw-" + [guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
    $cab = Join-Path $tmp 'driver.cab'
    Invoke-WebRequest -Uri $url -OutFile $cab -UseBasicParsing
    & (Join-Path $env:SystemRoot 'System32\expand.exe') $cab "-F:FW_ACC_00U.bin" $tmp | Out-Null
    $bin = Join-Path $tmp 'FW_ACC_00U.bin'
    if (-not (Test-Path $bin)) { throw 'FW_ACC_00U.bin not found in the download' }
    $actual = (Get-FileHash $bin -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $sum) { throw "Checksum mismatch: $actual" }
    Copy-Item $bin $Output -Force
    Write-Host "Firmware saved as $Output"
}
finally {
    Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
}
