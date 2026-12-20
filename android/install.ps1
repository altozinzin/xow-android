# Installs xow on a rooted Android box (userdebug build, "adb root" allowed)
# over adb, then reboots it. The running xow is left alone until the reboot:
# stopping and restarting it by hand can wedge the USB host of some boxes.
#
#   .\install.ps1 -Device 192.168.1.33:5555 [-Firmware C:\path\FW_ACC_00U.bin]
#
# The firmware is only needed on the first install (it goes to
# /system/etc/xow/xow_dongle.bin). Get it with ..\firmware.sh or see README.
param(
    [Parameter(Mandatory = $true)][string]$Device,
    [string]$Adb = 'adb',
    [string]$Firmware,
    [string]$Binary,
    [switch]$NoReboot
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
# Built binary (android\out\xow), or the one next to this script (release)
if (-not $Binary) {
    $Binary = Join-Path $here "out\xow"
    if (-not (Test-Path $Binary)) { $Binary = Join-Path $here "xow" }
}

function Invoke-Adb {
    & $Adb -s $Device @args
    if ($LASTEXITCODE -ne 0) { throw "adb $args failed" }
}

if (-not (Test-Path $Binary)) { throw "No binary at ${Binary}, run build.ps1 first" }

& $Adb connect $Device | Out-Null
Invoke-Adb root | Out-Null
Start-Sleep -Seconds 3
& $Adb connect $Device | Out-Null
Invoke-Adb wait-for-device
Invoke-Adb remount

$stage = '/data/local/tmp/xow-install'
Invoke-Adb shell "rm -rf $stage; mkdir -p $stage/kl"
Invoke-Adb push $Binary "$stage/xow"
Invoke-Adb push "$here\xowctl" "$stage/xowctl"
Invoke-Adb push "$here\xow.rc" "$stage/xow.rc"
Invoke-Adb push "$here\xow.conf.example" "$stage/xow.conf.example"
Get-ChildItem "$here\keylayout\*.kl" | ForEach-Object {
    Invoke-Adb push $_.FullName "$stage/kl/$($_.Name)"
}
if ($Firmware) { Invoke-Adb push $Firmware "$stage/xow_dongle.bin" }

# A running binary can't be overwritten in place: write a new file and rename it.
$script = @"
set -e
cd $stage
cp xow /system/bin/xow.new && chmod 755 /system/bin/xow.new && mv /system/bin/xow.new /system/bin/xow
cp xowctl /system/bin/xowctl && chmod 755 /system/bin/xowctl
cp xow.rc /system/etc/init/xow.rc && chmod 644 /system/etc/init/xow.rc
mkdir -p /system/etc/xow
if [ -f xow_dongle.bin ]; then cp xow_dongle.bin /system/etc/xow/xow_dongle.bin; fi
[ -f /system/etc/xow/xow_dongle.bin ] || echo 'warning: no firmware, use -Firmware'; chmod 644 /system/etc/xow/* 2>/dev/null || true
for f in kl/*.kl; do cp `$f /system/usr/keylayout/; chmod 644 /system/usr/keylayout/`$(basename `$f); done
mkdir -p /data/local/xow
cp xow.conf.example /data/local/xow/xow.conf.example
if [ ! -f /data/local/xow/xow.conf ]; then cp xow.conf.example /data/local/xow/xow.conf; fi
chmod 644 /data/local/xow/*
cd / && rm -rf $stage
sync
echo installed
"@
Invoke-Adb shell ($script -replace "`r", '')

if (-not $NoReboot) {
    Write-Host 'Rebooting the box...'
    Invoke-Adb reboot
}
