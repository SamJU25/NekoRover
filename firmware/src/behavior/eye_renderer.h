#pragma once
#include "core/shared_state.h"
#include <stdint.h>

namespace EyeRenderer {

void init();

// Renders 1 frame (60 Hz target) into Display's 240x140 active eye band via ping-pong DMA,
// plus low-rate rounded-corner-safe HUD & system overlays when state changes.
void renderFrame(float dt_sec, uint32_t now_ms, const EyeStateSnapshot& eye, const OverlayState& ov);

// Returns rolling measured FPS and last frame render+DMA duration in microseconds.
float    getMeasuredFps();
uint32_t getLastFrameUs();

}  // namespace EyeRenderer
