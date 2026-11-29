#include "cracktro_ui.h"
#include "font8x8.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef __ORBIS__
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#endif

namespace orbis_provisioner {

namespace {

inline uint32_t MakeBgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8)  |
           (static_cast<uint32_t>(b));
}

// Decode next UTF-8 codepoint (handles ASCII + 2-byte Latin-1 like ÅÄÖåäö).
uint32_t NextUtf8(const std::string& s, size_t& i) {
    const uint8_t c0 = static_cast<uint8_t>(s[i++]);
    if ((c0 & 0x80u) == 0) return c0;
    if ((c0 & 0xE0u) == 0xC0u && i < s.size()) {
        const uint8_t c1 = static_cast<uint8_t>(s[i++]);
        return ((static_cast<uint32_t>(c0 & 0x1Fu) << 6) | static_cast<uint32_t>(c1 & 0x3Fu));
    }
    return '?';
}

} // namespace

CracktroUi::CracktroUi() {
    stars_.resize(160);
    uint32_t seed = 0x51A7F00Du;
    auto rng = [&]() -> float {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed & 0xFFFFu) / 65535.0f;
    };
    for (auto& st : stars_) {
        st.x = (rng() - 0.5f) * 2.0f;
        st.y = (rng() - 0.5f) * 2.0f;
        st.z = 0.1f + rng() * 0.9f;
    }
}

CracktroUi::~CracktroUi() {
    Shutdown();
}

bool CracktroUi::Init(const std::string& url) {
    GenerateQrCode(url, qr_);
    frame_index_ = 0;

#ifdef __ORBIS__
    const size_t bytes = static_cast<size_t>(kWidth) * static_cast<size_t>(kHeight) * 4u * kBufferCount;
    constexpr size_t kAlign = 0x200000u;
    direct_mem_size_ = (bytes + kAlign - 1u) & ~(kAlign - 1u);

    video_handle_ = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, nullptr);
    if (video_handle_ < 0) return false;

    OrbisKernelEqueue eq{};
    if (sceKernelCreateEqueue(&eq, "orbis-prov-flip") < 0) {
        Shutdown();
        return false;
    }
    equeue_ = reinterpret_cast<void*>(eq);

    if (sceVideoOutAddFlipEvent(eq, video_handle_, nullptr) < 0) {
        Shutdown();
        return false;
    }

    off_t offset = 0;
    void* base = nullptr;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(),
                                      direct_mem_size_, kAlign, 3, &offset) < 0 ||
        sceKernelMapDirectMemory(&base, direct_mem_size_, 0x33, 0, offset, kAlign) < 0) {
        Shutdown();
        return false;
    }
    direct_mem_offset_ = static_cast<int64_t>(offset);
    mapped_base_ = base;

    for (int i = 0; i < kBufferCount; ++i) {
        buffers_[i] = static_cast<char*>(base) + static_cast<size_t>(i) * kWidth * kHeight * 4u;
        std::memset(buffers_[i], 0, static_cast<size_t>(kWidth) * kHeight * 4u);
    }

    OrbisVideoOutBufferAttribute attr{};
    sceVideoOutSetBufferAttribute(&attr, 0x80000000u, 1, 0, kWidth, kHeight, kWidth);
    if (sceVideoOutRegisterBuffers(video_handle_, 0, buffers_, kBufferCount, &attr) < 0) {
        Shutdown();
        return false;
    }
    // Flip rate 0 = 60 Hz on Orbis
    sceVideoOutSetFlipRate(video_handle_, 0);
    return true;
#else
    host_fb_.assign(static_cast<size_t>(kWidth) * static_cast<size_t>(kHeight), 0);
    last_fb_ = host_fb_.data();
    return true;
#endif
}

void CracktroUi::LoadArtwork(const std::string& path) {
    FILE* f = fopen(path.c_str(),"rb");
    if (!f) return;
    artwork_.resize(192*192);
    if (fread(artwork_.data(),sizeof(uint32_t),artwork_.size(),f) != artwork_.size()) artwork_.clear();
    fclose(f);
}

void CracktroUi::Shutdown() {
#ifdef __ORBIS__
    if (video_handle_ >= 0) {
        sceVideoOutUnregisterBuffers(video_handle_, 0);
        sceVideoOutClose(video_handle_);
        video_handle_ = -1;
    }
    if (equeue_) {
        sceKernelDeleteEqueue(reinterpret_cast<OrbisKernelEqueue>(equeue_));
        equeue_ = nullptr;
    }
    if (mapped_base_) {
        sceKernelMunmap(mapped_base_, direct_mem_size_);
        mapped_base_ = nullptr;
    }
    if (direct_mem_size_ > 0) {
        sceKernelReleaseDirectMemory(static_cast<off_t>(direct_mem_offset_), direct_mem_size_);
        direct_mem_size_ = 0;
        direct_mem_offset_ = 0;
    }
#endif
}

void CracktroUi::FillRect(uint32_t* fb, int x, int y, int w, int h, uint32_t bgra) {
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(kWidth, x + w);
    const int y1 = std::min(kHeight, y + h);
    for (int yy = y0; yy < y1; ++yy) {
        uint32_t* row = fb + static_cast<size_t>(yy) * kWidth;
        for (int xx = x0; xx < x1; ++xx) {
            row[xx] = bgra;
        }
    }
}

void CracktroUi::BlendRect(uint32_t* fb, int x, int y, int w, int h, uint32_t bgra, uint8_t alpha) {
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(kWidth, x + w);
    const int y1 = std::min(kHeight, y + h);
    const uint32_t sr = (bgra >> 16) & 0xFFu;
    const uint32_t sg = (bgra >> 8) & 0xFFu;
    const uint32_t sb = bgra & 0xFFu;
    const uint32_t inv = 255u - alpha;
    for (int yy = y0; yy < y1; ++yy) {
        uint32_t* row = fb + static_cast<size_t>(yy) * kWidth;
        for (int xx = x0; xx < x1; ++xx) {
            const uint32_t dst = row[xx];
            const uint32_t dr = (dst >> 16) & 0xFFu;
            const uint32_t dg = (dst >> 8) & 0xFFu;
            const uint32_t db = dst & 0xFFu;
            const uint8_t r = static_cast<uint8_t>((sr * alpha + dr * inv) >> 8);
            const uint8_t g = static_cast<uint8_t>((sg * alpha + dg * inv) >> 8);
            const uint8_t b = static_cast<uint8_t>((sb * alpha + db * inv) >> 8);
            row[xx] = MakeBgra(r, g, b);
        }
    }
}

void CracktroUi::DrawBorderRect(uint32_t* fb, int x, int y, int w, int h, int t, uint32_t bgra) {
    FillRect(fb, x, y, w, t, bgra);
    FillRect(fb, x, y + h - t, w, t, bgra);
    FillRect(fb, x, y, t, h, bgra);
    FillRect(fb, x + w - t, y, t, h, bgra);
}

void CracktroUi::DrawText(uint32_t* fb, int x, int y, const std::string& utf8, int scale, uint32_t bgra) {
    int cx = x;
    size_t i = 0;
    while (i < utf8.size()) {
        const uint32_t cp = NextUtf8(utf8, i);
        const uint8_t* glyph = GetGlyph8x8(cp);
        for (int gy = 0; gy < 8; ++gy) {
            const uint8_t bits = glyph[gy];
            if (!bits) continue;
            for (int gx = 0; gx < 8; ++gx) {
                if ((bits & (0x80u >> gx)) != 0) {
                    FillRect(fb, cx + gx * scale, y + gy * scale, scale, scale, bgra);
                }
            }
        }
        cx += 8 * scale;
    }
}

void CracktroUi::DrawQrCode(uint32_t* fb, int x, int y, int module_px) {
    if (qr_.size <= 0) return;
    const int quiet = 2;
    const int total_px = (qr_.size + quiet * 2) * module_px;
    FillRect(fb, x, y, total_px, total_px, MakeBgra(255, 255, 255));
    for (int my = 0; my < qr_.size; ++my) {
        for (int mx = 0; mx < qr_.size; ++mx) {
            if (qr_.Get(mx, my)) {
                FillRect(fb,
                         x + (mx + quiet) * module_px,
                         y + (my + quiet) * module_px,
                         module_px, module_px,
                         MakeBgra(10, 14, 24));
            }
        }
    }
}

void CracktroUi::DrawFrameToBuffer(uint32_t* fb, const GameManifest& manifest, SharedProvisionerState& state) {
    const float t = static_cast<float>(frame_index_) * 0.032f;

    // 1. Demoscene Plasma + Scanline Backdrop (fast 4x4 block evaluation with smooth sine table)
    for (int y = 0; y < kHeight; y += 2) {
        const float fy = static_cast<float>(y) * 0.011f;
        const float sy = std::sin(fy * 1.4f + t * 0.8f);
        const uint8_t scan_dim = ((y & 2) == 0) ? 255u : 228u;
        uint32_t* row0 = fb + static_cast<size_t>(y) * kWidth;
        uint32_t* row1 = (y + 1 < kHeight) ? (row0 + kWidth) : row0;

        for (int x = 0; x < kWidth; x += 4) {
            const float fx = static_cast<float>(x) * 0.0085f;
            const float v = sy + std::sin(fx * 1.7f - t) + std::sin((fx + fy) * 1.1f + t * 0.6f);
            const float n = (v + 3.0f) * (1.0f / 6.0f); // 0..1
            const uint8_t r = static_cast<uint8_t>((12.0f + n * 44.0f) * scan_dim / 255.0f);
            const uint8_t g = static_cast<uint8_t>((16.0f + n * 52.0f) * scan_dim / 255.0f);
            const uint8_t b = static_cast<uint8_t>((38.0f + n * 96.0f) * scan_dim / 255.0f);
            const uint32_t col = MakeBgra(r, g, b);
            row0[x] = row0[x + 1] = row0[x + 2] = row0[x + 3] = col;
            row1[x] = row1[x + 1] = row1[x + 2] = row1[x + 3] = col;
        }
    }

    // 2. 3D Parallax Starfield
    for (auto& st : stars_) {
        st.z -= 0.007f;
        if (st.z <= 0.05f) st.z = 1.0f;
        const int sx = static_cast<int>(kWidth * 0.5f + (st.x / st.z) * 420.0f);
        const int sy = static_cast<int>(kHeight * 0.5f + (st.y / st.z) * 260.0f);
        if (sx >= 2 && sx < kWidth - 2 && sy >= 2 && sy < kHeight - 2) {
            const uint8_t lum = static_cast<uint8_t>(std::min(255.0f, (1.1f - st.z) * 255.0f));
            const int sz = (st.z < 0.35f) ? 3 : 2;
            FillRect(fb, sx, sy, sz, sz, MakeBgra(lum, lum, 255));
        }
    }

    // 3. Demoscene Copper Raster Bars (top & bottom)
    for (int i = 0; i < 6; ++i) {
        const uint8_t glow = static_cast<uint8_t>(140 + static_cast<int>(100.0f * std::sin(t * 2.0f + i * 0.6f)));
        FillRect(fb, 0, 88 + i * 2, kWidth, 2, MakeBgra(0, glow, 255));
        FillRect(fb, 0, 650 + i * 2, kWidth, 2, MakeBgra(255, 46, glow));
    }

    // Snapshot shared state under lock
    ProvisionerPhase phase{};
    std::string url, cur_file, status_msg, err_msg;
    double speed_mbps = 0.0, progress = 0.0;
    VerificationReport verif;
    {
        std::lock_guard<std::mutex> lk(state.mu);
        phase = state.phase;
        url = state.url;
        cur_file = state.current_file;
        status_msg = state.status_message;
        err_msg = state.error_message;
        speed_mbps = state.speed_mbps;
        progress = state.progress;
        verif = state.verification;
    }

    // 4. Header Banner (Title + TitleID + Audio Mute Indicator)
    BlendRect(fb, 0, 0, kWidth, 88, MakeBgra(8, 12, 24), 215);
    DrawText(fb, 36, 18, manifest.presenter.empty() ? "ORBIS RECOMP PROVISIONER" : manifest.presenter, 3, MakeBgra(0, 229, 255));
    DrawText(fb, 36, 52, manifest.title + "  [" + manifest.title_id + "]", 2, MakeBgra(240, 246, 255));
    const bool muted = state.audio_muted.load();
    DrawText(fb, 1020, 34, muted ? "[AUDIO: MUTED]" : "[AUDIO: ON]", 2,
             muted ? MakeBgra(255, 196, 64) : MakeBgra(34, 229, 139));

    if (phase == ProvisionerPhase::kComplete && manifest.single_file_upload) {
        DrawText(fb, 96, 220, "Worms Armageddon is ready", 3, MakeBgra(255,230,100));
        DrawText(fb, 96, 310, "Open Package Installer and select", 2, MakeBgra(255,255,255));
        DrawText(fb, 96, 355, "EutherPort-Worms-SLES02332.pkg", 2, MakeBgra(255,255,255));
        return;
    }
    // 5. Left Card: URL + Scannable QR Code
    BlendRect(fb, 40, 118, 430, 506, MakeBgra(10, 16, 32), 220);
    DrawBorderRect(fb, 40, 118, 430, 506, 2, MakeBgra(0, 200, 255));
    DrawText(fb, 64, 136, manifest.presenter.empty() ? "SCAN QR OR OPEN URL:" : "Go to:", 2, MakeBgra(0, 229, 255));
    DrawText(fb, 64, 166, url, url.size()>25 ? 1 : 2, MakeBgra(255, 230, 100));

    const int mod_px = (qr_.size > 0) ? std::max(4, std::min(10, 320 / (qr_.size + 4))) : 8;
    const int qr_px = (qr_.size + 4) * mod_px;
    const int qr_x = 40 + (430 - qr_px) / 2;
    DrawQrCode(fb, qr_x, 210, mod_px);
    DrawText(fb, 64, 578, manifest.presenter.empty() ? "PLAIN HTTP ON LOCAL LAN" : "and follow instructions", 2, MakeBgra(150, 180, 220));

    // 6. Right Card: Live Transfer Progress, Speed & Manifest File Checklist
    BlendRect(fb, 500, 118, 740, 506, MakeBgra(10, 16, 32), 220);
    DrawBorderRect(fb, 500, 118, 740, 506, 2, MakeBgra(255, 46, 147));

    DrawText(fb, 526, 138, std::string("STATUS: ") + PhaseToString(phase), 2, MakeBgra(255, 255, 255));
    DrawText(fb, 526, 170, cur_file.empty() ? status_msg : ("FILE: " + cur_file), 2, MakeBgra(190, 220, 255));

    // Progress bar
    const int bar_x = 526, bar_y = 208, bar_w = 688, bar_h = 34;
    FillRect(fb, bar_x, bar_y, bar_w, bar_h, MakeBgra(16, 24, 44));
    DrawBorderRect(fb, bar_x, bar_y, bar_w, bar_h, 2, MakeBgra(0, 229, 255));
    const int fill_w = static_cast<int>(std::clamp(progress, 0.0, 1.0) * (bar_w - 4));
    if (fill_w > 0) {
        FillRect(fb, bar_x + 2, bar_y + 2, fill_w, bar_h - 4, MakeBgra(0, 210, 255));
    }

    char stats_line[128];
    std::snprintf(stats_line, sizeof(stats_line),
                  "%3d%%   SPEED: %.2f MB/s   VERIFIED: %zu / %zu",
                  static_cast<int>(std::clamp(progress, 0.0, 1.0) * 100.0 + 0.5),
                  speed_mbps,
                  verif.verified_count,
                  verif.required_count);
    DrawText(fb, 526, 256, stats_line, 2, MakeBgra(34, 229, 139));

    if (!err_msg.empty()) {
        DrawText(fb, 526, 290, "ERR: " + err_msg.substr(0, 38), 2, MakeBgra(255, 80, 96));
    }

    // Required Files Checklist
    DrawText(fb, 526, 330, "REQUIRED GAME FILES:", 2, MakeBgra(0, 229, 255));
    int fy = 362;
    const size_t max_rows = std::min<size_t>(verif.files.size(), 8u);
    for (size_t i = 0; i < max_rows; ++i) {
        const auto& f = verif.files[i];
        const bool ok = f.present && f.size_ok && f.hash_ok;
        const uint32_t col = ok ? MakeBgra(34, 229, 139)
                                : (f.present ? MakeBgra(255, 80, 96) : MakeBgra(255, 196, 64));
        const std::string tag = ok ? "[OK]   " : (f.present ? "[BAD]  " : "[MISS] ");
        DrawText(fb, 526, fy, tag + f.relative_path.substr(0, 34), 2, col);
        fy += 26;
    }

    if (!artwork_.empty())
        for (int row=0; row<192; ++row)
            std::copy_n(artwork_.data()+192*row,192,fb+(340+row)*kWidth+1000);
    // DS4 Controller Hints
    DrawText(fb, 526, 590, manifest.single_file_upload ? "TRIANGLE: MUTE MUSIC" : "DS4: [TRIANGLE] MUTE AUDIO   [OPTIONS] RE-VERIFY", 2, MakeBgra(150, 180, 220));

    // 7. Bottom Demoscene Sine-Wave Scroller
    BlendRect(fb, 0, 662, kWidth, 58, MakeBgra(6, 10, 20), 230);
    const std::string marquee = !manifest.display_hint.empty() ? manifest.display_hint :
        "*** ORBIS RECOMP PROVISIONER *** UPLOAD YOUR LEGAL BACKUP OVER LAN TO " + url +
        " *** ZERO COPYRIGHTED DATA IN PKG *** STREAMING 256KB CHUNKS DIRECT TO /DATA/RECOMP/" +
        manifest.title_id + " ***   ";
    const int char_w = 16;
    const int scroll_px = static_cast<int>((frame_index_ * 3u) % (marquee.size() * char_w));
    for (int sx = -scroll_px; sx < kWidth; sx += static_cast<int>(marquee.size()) * char_w) {
        for (size_t ci = 0; ci < marquee.size(); ++ci) {
            const int px = sx + static_cast<int>(ci) * char_w;
            if (px < -char_w || px > kWidth) continue;
            const int wy = 682 + static_cast<int>(std::sin(t * 2.4f + px * 0.015f) * 8.0f);
            DrawText(fb, px, wy, std::string(1, marquee[ci]), 2, MakeBgra(0, 240, 255));
        }
    }
}

bool CracktroUi::RenderFrame(const GameManifest& manifest, SharedProvisionerState& state) {
#ifdef __ORBIS__
    if (video_handle_ < 0) return false;
    const int idx = static_cast<int>(frame_index_ % kBufferCount);
    auto* fb = static_cast<uint32_t*>(buffers_[idx]);
    DrawFrameToBuffer(fb, manifest, state);
    last_fb_ = fb;

    // Wait for previous flip before submitting a new one so we never tear or overwrite an active buffer.
    if (flip_arg_ > 0) {
        OrbisVideoOutFlipStatus st{};
        while (sceVideoOutGetFlipStatus(video_handle_, &st) >= 0) {
            if (st.num && st.flipArg >= flip_arg_) break;
            OrbisKernelEvent ev{};
            OrbisKernelUseconds timeout = 50000; // 50 ms
            int count = 0;
            if (sceKernelWaitEqueue(reinterpret_cast<OrbisKernelEqueue>(equeue_), &ev, 1, &count, &timeout) < 0) {
                break;
            }
        }
    }

    ++flip_arg_;
    sceVideoOutSubmitFlip(video_handle_, idx, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_arg_);
    ++frame_index_;
    return true;
#else
    if (host_fb_.empty()) return false;
    DrawFrameToBuffer(host_fb_.data(), manifest, state);
    last_fb_ = host_fb_.data();
    ++frame_index_;
    return true;
#endif
}

} // namespace orbis_provisioner
