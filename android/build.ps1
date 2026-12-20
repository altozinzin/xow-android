# Builds xow for Android (32-bit ARM, static binary) on Windows with Zig.
#
#   powershell -ExecutionPolicy Bypass -File android\build.ps1 -Zig C:\outils\zig\zig.exe -LibUsb C:\src\libusb
#
# Zig:    https://ziglang.org/download/ (tested with 0.17.1, zip "x86_64-windows")
# libusb: https://github.com/libusb/libusb (tested with tag v1.0.30)
# Output: android\out\xow
param(
    [Parameter(Mandatory = $true)][string]$Zig,
    [Parameter(Mandatory = $true)][string]$LibUsb,
    [string]$Firmware = '/system/etc/xow/xow_dongle.bin',
    [string]$Config = '/data/local/xow/xow.conf',
    [string]$Version = 'android-1.0',
    # arm-linux-musleabihf suits 32-bit Android userlands (armeabi-v7a)
    # aarch64-linux-musl suits 64-bit ones (arm64-v8a)
    [string]$Target = 'arm-linux-musleabihf',
    [string]$Cpu = 'cortex_a7',
    [switch]$DebugBuild
)
$ErrorActionPreference = 'Stop'

$repo = Split-Path $PSScriptRoot -Parent
$out = Join-Path $PSScriptRoot 'out'
$obj = Join-Path $out "obj-$Target"
$inc = Join-Path $out 'include'
New-Item -ItemType Directory -Force $obj, (Join-Path $inc 'libusb-1.0') | Out-Null
Copy-Item (Join-Path $LibUsb 'libusb\libusb.h') (Join-Path $inc 'libusb-1.0\libusb.h') -Force

# Keep Zig's caches next to the build instead of the user profile
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $out 'cache-global'
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $out 'cache-local'

$optimize = @('-O2')
if ($DebugBuild) { $optimize = @('-Og', '-g', '-DDEBUG') }

# __USE_TIME_BITS64: with musl on 32-bit ARM, struct input_event must keep
# the 16-byte layout of the kernel (the 64-bit time layout breaks uinput)
$common = @('-target', $Target, "-mcpu=$Cpu", '-D__USE_TIME_BITS64') + $optimize

$objects = @()

$usbSanitize = @()
if ($DebugBuild) { $usbSanitize += '-fno-sanitize=alignment' }

$usbSources = 'core.c', 'descriptor.c', 'hotplug.c', 'io.c', 'strerror.c', 'sync.c',
    'os\events_posix.c', 'os\threads_posix.c', 'os\linux_usbfs.c', 'os\linux_netlink.c'
foreach ($f in $usbSources) {
    $o = Join-Path $obj "usb_$([IO.Path]::GetFileNameWithoutExtension($f)).o"
    # Debug builds use UBSan: libusb's list macros (container_of on the list
    # head) trip its alignment check without ever reading through the pointer
    & $Zig cc @common @usbSanitize -D_GNU_SOURCE "-I$LibUsb\android" "-I$LibUsb\libusb" "-I$LibUsb\libusb\os" `
        -c (Join-Path $LibUsb "libusb\$f") -o $o
    if ($LASTEXITCODE) { throw "build failed: $f" }
    $objects += $o
}

# Stops the build if the input_event layout is wrong for this target
$check = Join-Path $out 'check.cpp'
Set-Content $check @'
#include <linux/input.h>
static_assert(sizeof(void *) == 8 || sizeof(struct input_event) == 16,
    "struct input_event must be 16 bytes on 32-bit targets");
'@
& $Zig c++ @common -std=c++11 -c $check -o (Join-Path $obj 'check.o')
if ($LASTEXITCODE) { throw 'wrong size for struct input_event' }

# Build constants go through a header: quotes inside -D arguments
# don't survive the trip through Windows PowerShell 5.1
$defines = Join-Path $out 'build-config.h'
Set-Content $defines @"
#define VERSION "$Version"
#define FIRMWARE "$Firmware"
#define CONFIG_FILE "$Config"
#define RUMBLE_PLAY_ON_UPLOAD_DEFAULT true
"@
$sources = Get-ChildItem $repo -Recurse -Filter *.cpp |
    Where-Object { $_.FullName -notlike "$PSScriptRoot*" -and $_.FullName -notlike "*\.git\*" }
foreach ($f in $sources) {
    $name = $f.FullName.Substring($repo.Length + 1).Replace('\', '_').Replace('.cpp', '')
    $o = Join-Path $obj "xow_$name.o"
    & $Zig c++ @common -std=c++11 -Wall -Wpedantic -include $defines -isystem $inc -c $f.FullName -o $o
    if ($LASTEXITCODE) { throw "build failed: $($f.Name)" }
    $objects += $o
}

$binary = Join-Path $out 'xow'
# Arrays are built explicitly: a one-item array returned by "if" becomes a string
$strip = @()
if (-not $DebugBuild) { $strip += '-s' }
& $Zig c++ @common -static @strip @objects -lpthread -o $binary
if ($LASTEXITCODE) { throw 'link failed' }

Get-Item $binary | Select-Object FullName, Length
