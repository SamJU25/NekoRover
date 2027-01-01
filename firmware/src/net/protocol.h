#pragma once
#include <stddef.h>
#include <stdint.h>

namespace Protocol {

// Processes one unified JSON command frame (max 512 B) from either WebSocket or BLE GATT.
// Writes optional JSON ack response into out_reply (returns length > 0 if reply should be sent).
size_t handleCommand(const char* json_in, size_t len, char* out_reply, size_t reply_cap);

// Builds compact telemetry JSON packet (< 225 B, fits single BLE MTU 247 notify & WebSocket).
size_t buildTelemetryJson(char* out_buf, size_t cap);

}  // namespace Protocol
