# Flashes Espressif's bundled WakeNet ("Hi ESP") + MultiNet English model image
# to NekoRover's `model` partition at offset 0xC90000 (one-time flash per board!).
param(
    [string]$Port = "COM3"
)

$ErrorActionPreference = "Stop"
$pioHome  = if ($env:PLATFORMIO_CORE_DIR) { $env:PLATFORMIO_CORE_DIR } else { Join-Path $env:USERPROFILE ".platformio" }
$srmodels = Join-Path $pioHome "packages\framework-arduinoespressif32-libs\esp32s3\esp_sr\srmodels.bin"
$esptool  = Join-Path $pioHome "packages\tool-esptoolpy\esptool.py"
$python   = Join-Path $pioHome "penv\Scripts\python.exe"
if (-not (Test-Path $python)) { $python = "python" }

if (-not (Test-Path $srmodels)) {
    Write-Error "srmodels.bin not found at $srmodels. Run 'pio run -e nekorover_s3_n16r8' once first."
}
if (-not (Test-Path $esptool)) {
    Write-Error "esptool.py not found at $esptool. Run 'pio run -e nekorover_s3_n16r8' once first."
}
$modelBytes = (Get-Item $srmodels).Length
if ($modelBytes -gt 0x300000) {
    Write-Error "srmodels.bin ($modelBytes B) exceeds 3 MB (0x300000) model partition!"
}

Write-Host "[NekoRover] Flashing offline voice models (WakeNet 'Hi ESP' + MultiNet EN) to 0xC90000 on $Port..."
& $python $esptool --chip esp32s3 --port $Port --baud 921600 write_flash 0xC90000 $srmodels
Write-Host "[NekoRover] Done! Reboot NekoRover and say 'Hi ESP' -> 'Come here', 'Dance now', 'Do a spin', 'Good boy', 'Sleep now'!"
