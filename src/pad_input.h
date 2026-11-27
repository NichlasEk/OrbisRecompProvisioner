#pragma once

#include <cstdint>

namespace orbis_provisioner {

/// Edge-triggered DualShock 4 actions polled each 60 FPS frame.
struct PadActions {
    bool toggle_mute = false;    ///< Triangle pressed: mute/unmute tracker audio
    bool trigger_verify = false; ///< Options pressed: re-verify game data immediately
};

/// Lightweight DualShock 4 (scePad) input handler for PS4 cracktro UI.
/// Cleanly opens on Init() and closes via scePadClose() on Shutdown() so the game
/// can take over scePad without handle conflicts.
class PadInput {
public:
    PadInput() = default;
    ~PadInput();

    bool Init();
    void Shutdown();
    PadActions Poll();

    /// Update DS4 lightbar color (e.g. cyan while waiting, green on completion).
    void SetLightBar(uint8_t r, uint8_t g, uint8_t b);

private:
    int32_t  pad_handle_ = -1;
    uint32_t prev_buttons_ = 0;
};

} // namespace orbis_provisioner
