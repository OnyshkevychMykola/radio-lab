# Build, flash and read serial output of an ESP32-S3 sketch (DevKitC-1 N16R8, native USB port).
#
#   .\tools\esp32-run.ps1 -Sketch experiments\03-cc1101-spi-id\cc1101_id [-Port COM6] [-Seconds 10]
#   .\tools\esp32-run.ps1 -NoFlash -Seconds 20     # only reset the board and read output
#
# Why the watchdog reset: on Windows, esptool's normal "hard reset via RTS" over the
# ESP32-S3 USB-Serial/JTAG port leaves the chip in the ROM bootloader, so the sketch never
# starts. A watchdog reset boots the application reliably.
param(
    [string]$Sketch,
    [string]$Port = "COM6",
    [int]$Seconds = 10,
    [switch]$NoFlash
)
$ErrorActionPreference = "Stop"
$cli = "$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
$esptool = Get-ChildItem "$env:LOCALAPPDATA\Arduino15\packages\esp32\tools\esptool_py" -Recurse -Filter esptool.exe |
    Select-Object -First 1 -ExpandProperty FullName
$fqbn = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,CDCOnBoot=cdc"

if (-not $NoFlash) {
    if (-not $Sketch) { throw "Give -Sketch <folder> or -NoFlash" }
    & $cli compile --fqbn $fqbn $Sketch
    if ($LASTEXITCODE) { throw "compile failed" }
    & $cli upload --fqbn $fqbn -p $Port $Sketch
    if ($LASTEXITCODE) { throw "upload failed (try: hold BOOT, tap RST, release BOOT)" }
}

Start-Sleep -Seconds 2   # after upload the USB port re-enumerates; give Windows a moment
# Enter the bootloader (works whether the sketch is running or not), then watchdog-reset into the app.
$ErrorActionPreference = "Continue"
& $esptool --port $Port --before default-reset --after watchdog-reset read-mac 2>&1 | Out-Null

$text = ""
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt 10) {
    try {
        $sp = New-Object System.IO.Ports.SerialPort $Port, 115200
        $sp.Open(); $sp.RtsEnable = $false; $sp.DtrEnable = $false
        $end = (Get-Date).AddSeconds($Seconds)
        while ((Get-Date) -lt $end) { $text += $sp.ReadExisting(); Start-Sleep -Milliseconds 100 }
        $sp.Close()
        break
    } catch { Start-Sleep -Milliseconds 150 }
}
$text
