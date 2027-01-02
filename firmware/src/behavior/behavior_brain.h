#pragma once
#include "core/shared_state.h"
#include <stdint.h>

namespace BehaviorBrain {

// Starts Core 1 50 Hz Priority 4 EMO-style Pet Brain Task (TWDT-guarded).
bool start();

// External control hooks (used by Phase 5 WebSocket & BLE GATT).
void setMode(PetMode mode);
void triggerEmotion(EmotionId emo, uint32_t duration_ms = 4000u);
void setTeleopVelocity(float linear, float angular, uint32_t now_ms);
void resetPersonality();
bool wantsAutoCv();
bool isStationarySafe();

}  // namespace BehaviorBrain
