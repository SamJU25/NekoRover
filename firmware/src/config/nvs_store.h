#pragma once
#include "config/neko_config.h"

namespace NvsStore {

// Loads NekoConfig from NVS (or creates defaults + random 6-digit TRNG PIN),
// clamps all bounds, and publishes to g_state.config.
bool init();

// Validates, computes CRC32, persists to NVS, and publishes live to SeqLock.
bool save(const NekoConfig& cfg);

// Atomic mutex-protected read-modify-write transaction across Core 0 & Core 1 (writes flash immediately).
bool update(void (*mutator)(NekoConfig& cfg, void* ctx), void* ctx = nullptr);

// Updates RAM config immediately and marks NVS dirty so flash erase waits until stationary/safe.
bool updateLive(void (*mutator)(NekoConfig& cfg, void* ctx), void* ctx = nullptr);

// Flushes deferred updateLive() changes to NVS once stationary and debounced (>= 1000 ms).
bool flushIfDirty(uint32_t now_ms, bool stationary_safe);

// Bypasses the 1000 ms debounce so LowBattery10/Halt flushes personality memory on the next loop() tick.
void requestImmediateFlush();

// Returns true if deferred NVS changes have not yet been flushed to flash.
bool isDirty();

// Wipes NVS calibration + Wi-Fi slots, regenerates a fresh 6-digit PIN, and publishes defaults.
bool factoryReset();

// Verifies a 6-digit PIN string against stored SHA-256 hash (constant-time compare).
bool verifyPin(const char* pin);

// Generates a new random 6-digit PIN using hardware TRNG (esp_random).
void generateRandomPin(NekoConfig& cfg);

}  // namespace NvsStore
