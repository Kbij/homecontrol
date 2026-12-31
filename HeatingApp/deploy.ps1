# Builds the app and installs it on the phone, without Android Studio. See README.md.
#   .\deploy.ps1                          phone on USB, or already connected over wifi
#   .\deploy.ps1 -Ip 192.168.10.50:37123  connect over wifi first (port of the Wireless debugging screen)
#   .\deploy.ps1 -Pair 192.168.10.50:41234  pair once, asks for the code (port of the pairing window)
#   .\deploy.ps1 -BuildOnly               only build
param([string]$Ip, [string]$Pair, [switch]$BuildOnly,
    [string]$Jdk = "D:\Android\Android Studio\jbr",
    [string]$Adb = "C:\adb\platform-tools\adb.exe")
$ErrorActionPreference = "Stop"
$package = "com.koen.heating"
$apk = "$PSScriptRoot\app\build\outputs\apk\debug\app-debug.apk"
function Assert-Ok($What) { if ($LASTEXITCODE -ne 0) { throw "$What failed" } }

if (-not $BuildOnly -and -not (Test-Path $Adb)) { throw "adb not found: $Adb (use -Adb)" }

if ($Pair) {
    $code = Read-Host "Pairing code on the phone"
    $answer = & $Adb pair $Pair $code
    Write-Host $answer
    # adb also exits with 0 when pairing fails
    if ("$answer" -notmatch 'Successfully paired') { throw "Pairing failed. Use the port and the code of the pairing window, and keep it open." }
    Write-Host "Paired. Now run: .\deploy.ps1 -Ip <address:port of the Wireless debugging screen>"
    return
}

# Find the phone before building, so a missing phone shows at once.
if (-not $BuildOnly) {
    if ($Ip) {
        if ($Ip -notmatch ':\d+$') { throw "Give the port too: -Ip <address:port>" }
        # adb can report success here even when it fails, so the device list below decides.
        & $Adb connect $Ip
    }
    $lines = @(& $Adb devices -l | Select-Object -Skip 1 | Where-Object { $_.Trim() })
    Assert-Ok "Listing the devices"
    $ready = @($lines | Where-Object { $_ -match '^\S+\s+device\b' })
    if ($Ip) { $ready = @($ready | Where-Object { ($_ -split '\s+')[0] -eq $Ip }) }
    if ($ready.Count -eq 0) {
        $lines | ForEach-Object { Write-Host $_ }
        throw "No phone ready. Turn on USB or wireless debugging and accept the question on the phone. If the port is right, the phone may not know this pc (any more): pair again with -Pair."
    }
    $choice = 0
    if ($ready.Count -gt 1) {
        for ($i = 0; $i -lt $ready.Count; $i++) { Write-Host "$($i + 1): $($ready[$i])" }
        $answer = Read-Host "Which device (1-$($ready.Count))"
        if ($answer -notmatch '^\d{1,3}$' -or [int]$answer -lt 1 -or [int]$answer -gt $ready.Count) { throw "No such device" }
        $choice = [int]$answer - 1
    }
    $serial = ($ready[$choice] -split '\s+')[0]
}

if (-not (Test-Path "$Jdk\bin\java.exe")) { throw "JDK not found: $Jdk (use -Jdk)" }
$oldJavaHome = $env:JAVA_HOME
try {
    $env:JAVA_HOME = $Jdk  # the default Java of this pc is too new for this version of Gradle
    & "$PSScriptRoot\gradlew.bat" -p $PSScriptRoot assembleDebug --console=plain -q
    Assert-Ok "Building"
} finally {
    $env:JAVA_HOME = $oldJavaHome
}
Write-Host "Built: $apk"
if ($BuildOnly) { return }

& $Adb -s $serial install -r $apk  # -r keeps the settings of the app
if ($LASTEXITCODE -ne 0) {
    throw "Installing failed. With INSTALL_FAILED_UPDATE_INCOMPATIBLE: remove the app from the phone first."
}
& $Adb -s $serial shell am start -n "$package/.MainActivity"
Assert-Ok "Starting the app"
