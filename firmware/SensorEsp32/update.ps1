# Sends build\SensorEsp32.bin to a sensor over wifi. Build first: idf.py build
# Usage: .\update.ps1 heating-living.lan     (or the IP address)
param([Parameter(Mandatory = $true)][string]$Address)

$bin = "$PSScriptRoot\build\SensorEsp32.bin"
if (-not (Test-Path $bin)) { throw "$bin not found, run: idf.py build" }

# curl.exe: the real curl, not the PowerShell alias. The address must not go through a proxy.
curl.exe --silent --show-error --fail-with-body --noproxy "*" --connect-timeout 10 --max-time 180 -H "Expect:" -H "Content-Type: application/octet-stream" --data-binary "@$bin" "http://$Address/update"
exit $LASTEXITCODE
