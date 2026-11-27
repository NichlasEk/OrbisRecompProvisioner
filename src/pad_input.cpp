#include "pad_input.h"

#ifdef __ORBIS__
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#endif

namespace orbis_provisioner {

PadInput::~PadInput() {
    Shutdown();
}

bool PadInput::Init() {
    prev_buttons_ = 0;
#ifdef __ORBIS__
    sceUserServiceInitialize(nullptr);
    int32_t user_id = -1;
    if (sceUserServiceGetInitialUser(&user_id) < 0 || user_id < 0) {
        return false;
    }
    scePadInit();
    pad_handle_ = scePadOpen(user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
    if (pad_handle_ < 0) {
        pad_handle_ = -1;
        return false;
    }
    SetLightBar(0, 229, 255); // Demoscene cyan
    return true;
#else
    return true;
#endif
}

void PadInput::Shutdown() {
#ifdef __ORBIS__
    if (pad_handle_ >= 0) {
        scePadResetLightBar(pad_handle_);
        scePadClose(pad_handle_);
        pad_handle_ = -1;
    }
#endif
    prev_buttons_ = 0;
}

void PadInput::SetLightBar(uint8_t r, uint8_t g, uint8_t b) {
#ifdef __ORBIS__
    if (pad_handle_ >= 0) {
        OrbisPadColor col{r, g, b, 255};
        scePadSetLightBar(pad_handle_, &col);
    }
#else
    (void)r; (void)g; (void)b;
#endif
}

PadActions PadInput::Poll() {
    PadActions actions{};
#ifdef __ORBIS__
    if (pad_handle_ < 0) return actions;
    OrbisPadData data{};
    if (scePadReadState(pad_handle_, &data) == 0 && data.connected) {
        const uint32_t cur = data.buttons;
        const uint32_t newly_pressed = cur & ~prev_buttons_;
        prev_buttons_ = cur;

        if ((newly_pressed & ORBIS_PAD_BUTTON_TRIANGLE) != 0) {
            actions.toggle_mute = true;
        }
        if ((newly_pressed & ORBIS_PAD_BUTTON_OPTIONS) != 0) {
            actions.trigger_verify = true;
        }
    }
#endif
    return actions;
}

} // namespace orbis_provisioner
