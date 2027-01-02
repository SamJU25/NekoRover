#pragma once
#include <esp_http_server.h>
#include <stddef.h>
#include <stdint.h>

namespace AuthSession {

bool init();

// Verifies 6-digit PIN (rate-limited: 5 failures -> 30 s lockout).
// On success, writes 32-char hex session token into out_token (min 33 bytes) and returns true.
bool loginWithPin(const char* pin, char* out_token, size_t out_size, uint32_t* retry_after_sec = nullptr);

// Validates token string directly (used by WebSocket / Bearer / Cookie).
bool validateToken(const char* token);

// Extracts token from "Authorization: Bearer <tok>" (Flutter) or "Cookie: neko_sid=<tok>" (Browser).
// Query param "?token=<tok>" is accepted ONLY when allow_query_token=true (WS / MJPEG stream).
bool isRequestAuthorized(httpd_req_t* req, bool allow_query_token = false);

void clearAllSessions();

}  // namespace AuthSession
