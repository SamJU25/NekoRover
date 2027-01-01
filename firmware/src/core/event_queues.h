#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <stdint.h>

enum class TouchEventType : uint8_t {
    Tap = 0,
    Pet,
    CuddleStart,
    CuddleEnd,
    GrumpyPoke,
    PairingHold,
    FactoryResetProgress,
    FactoryResetCancel,
    FactoryResetTrigger,
    OtaConfirmTap
};

struct TouchEvent {
    TouchEventType type;
    uint8_t        param;  // progress_pct for FactoryResetProgress, tap_count for Pet
};

enum class SafetyEventType : uint8_t {
    CliffLeft = 0,
    CliffRight,
    CliffBoth,
    ObstacleEmergency,
    LedgeTrap,
    MotorStall,
    LowBattery20,
    LowBattery10,
    LowBatteryHalt,
    PickedUp
};

struct SafetyEvent {
    SafetyEventType type;
    int16_t         value;  // distance mm or battery pct
};

enum class AudioCueId : uint8_t {
    None = 0,
    WakeChirp,
    HappyPurr,
    ExcitedChirp,
    CuriousWarble,
    StartledGasp,
    GrumpyGrumble,
    SleepyYawn,
    AffectionSigh,
    DizzyWhimper,
    ListeningHmm,
    ShutterClick,
    LowBatteryChime,
    PairingChime,
    ResetBeep
};

struct AudioCueEvent {
    AudioCueId id;
    float      pitch_jitter;  // 0.94..1.06
};

namespace EventQueues {

bool init();

bool sendTouch(const TouchEvent& ev);
bool recvTouch(TouchEvent& out);

bool sendSafety(const SafetyEvent& ev);
bool recvSafety(SafetyEvent& out);

bool sendAudioCue(const AudioCueEvent& ev);
bool peekAudioCue(AudioCueEvent& out);
bool recvAudioCue(AudioCueEvent& out);

}  // namespace EventQueues
