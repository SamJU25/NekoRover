#pragma once
#include <stdint.h>

namespace WebServer {

// Starts ESP-IDF esp_http_server on Port 80 (Rescue UI, /api/login, /ws, /api/capture, /api/ota)
// and Port 81 (/stream authenticated MJPEG FPV).
bool start();

bool isFpvStreaming();

}  // namespace WebServer
