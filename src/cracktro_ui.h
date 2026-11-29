#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "OrbisRecompProvisioner/Provisioner.h"
#include "provisioner_state.h"
#include "qrcodegen.h"

namespace orbis_provisioner {

/// 60 FPS Demoscene/Cracktro framebuffer renderer.
/// On Orbis (__ORBIS__): triple-buffered 1280x720 BGRA via sceVideoOut + DirectMemory.
/// On Host (Linux): software 1280x720 BGRA framebuffer (verifiable in tests).
class CracktroUi {
public:
    static constexpr int kWidth  = 1280;
    static constexpr int kHeight = 720;

    CracktroUi();
    ~CracktroUi();

    bool Init(const std::string& url);
    void LoadArtwork(const std::string& path);
    void Shutdown();

    /// Render one 60 FPS cracktro frame and present it to sceVideoOut (or host buffer).
    bool RenderFrame(const GameManifest& manifest, SharedProvisionerState& state);

    /// Access last rendered BGRA framebuffer (for host screenshot/testing).
    const uint32_t* Framebuffer() const { return last_fb_; }

private:
    struct Star {
        float x, y, z;
    };

    void DrawFrameToBuffer(uint32_t* fb, const GameManifest& manifest, SharedProvisionerState& state);
    void FillRect(uint32_t* fb, int x, int y, int w, int h, uint32_t bgra);
    void BlendRect(uint32_t* fb, int x, int y, int w, int h, uint32_t bgra, uint8_t alpha);
    void DrawBorderRect(uint32_t* fb, int x, int y, int w, int h, int thickness, uint32_t bgra);
    void DrawText(uint32_t* fb, int x, int y, const std::string& utf8, int scale, uint32_t bgra);
    void DrawQrCode(uint32_t* fb, int x, int y, int module_px);

    std::vector<uint32_t> artwork_;
    QrCode            qr_{};
    std::vector<Star> stars_;
    uint64_t          frame_index_ = 0;
    uint32_t*         last_fb_ = nullptr;

#ifdef __ORBIS__
    static constexpr int kBufferCount = 3;
    int               video_handle_ = -1;
    void*             equeue_ = nullptr;
    void*             buffers_[kBufferCount]{};
    void*             mapped_base_ = nullptr;
    int64_t           direct_mem_offset_ = 0;
    size_t            direct_mem_size_ = 0;
    int64_t           flip_arg_ = 0;
#else
    std::vector<uint32_t> host_fb_;
#endif
};

} // namespace orbis_provisioner
