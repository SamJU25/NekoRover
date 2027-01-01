#pragma once
#include <stdint.h>

namespace SafetyTask {

// Starts Core 1 100 Hz Priority 6 Safety & Motor Control Task (TWDT-guarded).
bool start(bool brownout_boot);

// External hooks for Phase 5 OTA / Charging interlocks.
void setOtaConfirmPending(bool pending);
void setOtaActive(bool active);
bool isReflexActive();
bool isLowBattHaltActive();

}  // namespace SafetyTask
