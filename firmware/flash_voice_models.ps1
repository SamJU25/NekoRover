# Flashes Espressif's bundled WakeNet ("Hi ESP") + MultiNet English model image
# to NekoRover's `model` partition at offset 0x810000 (one-time flash per board!).
param(
    [string]$Port = "COM3"
)

$ErrorActionPreference = "Stop"
$srmodels = "C:\Users\Sam\.platformio\packages\framework-arduinoespressif32-libs\esp32s3\esp_sr\srmodels.bin"
$esptool  = "C:\Users\Sam\.platformio\packages\tool-esptoolpy\esptool.py"
$python   = "C:\Users\Sam\AppData\Local\Programs\Python\Python314\python.exe"

if (-not (Test-Path $srmodels)) {
    Write-Error "srmodels.bin not found at $srmodels. Run 'pio run' once first to download ESP32-S3 framework."
}

Write-Host "[NekoRover] Flashing offline voice models (WakeNet 'Hi ESP' + MultiNet EN) to 0x810000 on $Port..."
& $python $esptool --chip esp32s3 --port $Port --baud 921600 write_flash 0x810000 $srmodels
Write-Host "[NekoRover] Done! Reboot NekoRover and say 'Hi ESP' -> 'Come here', 'Dance now', 'Do a spin', 'Good boy', 'Sleep now'!"
