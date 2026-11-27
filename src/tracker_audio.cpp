#include "tracker_audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef __ORBIS__
#include <orbis/AudioOut.h>
#include <orbis/libkernel.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

namespace orbis_provisioner {

namespace {

constexpr double   kSampleRate = 48000.0;
constexpr double   kAmigaPalClock = 7093789.2;
constexpr uint32_t kAudioBlockSamples = 256u;

inline uint16_t ReadU16BE(const uint8_t* p) {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

inline void WriteU16BE(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[1] = static_cast<uint8_t>(v & 0xFFu);
}

// Helper to write a 4-byte ProTracker pattern cell.
void WriteCell(uint8_t* pat, int row, int ch, uint8_t sample, uint16_t period, uint8_t eff, uint8_t param) {
    uint8_t* cell = pat + (row * 4 + ch) * 4;
    cell[0] = static_cast<uint8_t>((sample & 0xF0u) | ((period >> 8) & 0x0Fu));
    cell[1] = static_cast<uint8_t>(period & 0xFFu);
    cell[2] = static_cast<uint8_t>(((sample & 0x0Fu) << 4) | (eff & 0x0Fu));
    cell[3] = param;
}

} // namespace

std::vector<uint8_t> BuildDefaultCracktroMod() {
    // Valid 4-channel ProTracker "M.K." .mod with 4 synthesized chiptune instruments & 2 patterns.
    constexpr size_t kNumPatterns = 2;
    constexpr size_t kInstLen[4] = {64, 64, 64, 256}; // bytes (even, in 2-byte words)
    const size_t total_samples_bytes = kInstLen[0] + kInstLen[1] + kInstLen[2] + kInstLen[3];
    const size_t total_size = 1084u + kNumPatterns * 1024u + total_samples_bytes;

    std::vector<uint8_t> mod(total_size, 0);
    std::memcpy(mod.data(), "ORBIS CRACKTRO LOOP", 19);

    // Sample headers (offset 20, 30 bytes each)
    const uint8_t vols[4] = {54, 48, 36, 42};
    for (int i = 0; i < 4; ++i) {
        uint8_t* sh = mod.data() + 20 + i * 30;
        WriteU16BE(sh + 22, static_cast<uint16_t>(kInstLen[i] / 2)); // length in words
        sh[24] = 0;       // finetune
        sh[25] = vols[i]; // volume
        if (i < 3) {
            WriteU16BE(sh + 26, 0);                                     // loop start
            WriteU16BE(sh + 28, static_cast<uint16_t>(kInstLen[i] / 2)); // loop len (continuous wave)
        } else {
            WriteU16BE(sh + 26, 0);
            WriteU16BE(sh + 28, 1); // percussion: one-shot
        }
    }

    mod[950] = 2;    // song length = 2 orders
    mod[951] = 127;  // restart byte
    mod[952] = 0;    // order 0 -> pattern 0
    mod[953] = 1;    // order 1 -> pattern 1
    std::memcpy(mod.data() + 1080, "M.K.", 4);

    // Amiga ProTracker periods for an energetic E-minor / C-major demoscene melody
    static constexpr uint16_t kLead0[16] = {
        320, 0, 254, 214, 190, 214, 254, 320,
        360, 0, 320, 254, 240, 254, 320, 381
    };
    static constexpr uint16_t kLead1[16] = {
        254, 214, 190, 160, 190, 214, 254, 285,
        320, 285, 254, 214, 254, 320, 360, 320
    };
    static constexpr uint16_t kBass[8] = {
        640, 640, 508, 508, 762, 762, 678, 678
    };
    static constexpr uint16_t kArp[4] = { 320, 254, 381, 360 };

    for (size_t p = 0; p < kNumPatterns; ++p) {
        uint8_t* pat = mod.data() + 1084u + p * 1024u;
        for (int row = 0; row < 64; ++row) {
            // Channel 0: pulse lead
            const uint16_t lp = (p == 0) ? kLead0[(row / 2) % 16] : kLead1[(row / 2) % 16];
            if ((row % 2) == 0 && lp != 0) {
                WriteCell(pat, row, 0, 1, lp, 0x0, 0x00);
            }
            // Channel 1: triangle/saw bass
            if ((row % 4) == 0) {
                WriteCell(pat, row, 1, 2, kBass[(row / 8) % 8], 0x0, 0x00);
            }
            // Channel 2: classic C64/Amiga 0xy chord arpeggio!
            if ((row % 8) == 0) {
                const uint8_t arp_param = ((row / 16) % 2 == 0) ? 0x37u : 0x47u;
                WriteCell(pat, row, 2, 3, kArp[(row / 16) % 4], 0x0, arp_param);
            }
            // Channel 3: crisp noise percussion on beat
            if ((row % 4) == 2) {
                WriteCell(pat, row, 3, 4, 220, 0x0, 0x00);
            }
        }
    }

    // Synthesize 8-bit signed PCM waveforms for the 4 instruments
    int8_t* pcm = reinterpret_cast<int8_t*>(mod.data() + 1084u + kNumPatterns * 1024u);
    // Inst 1: 25% duty pulse wave (lead)
    for (size_t i = 0; i < kInstLen[0]; ++i) {
        pcm[i] = (i < kInstLen[0] / 4) ? 105 : -75;
    }
    pcm += kInstLen[0];
    // Inst 2: triangle/saw bass
    for (size_t i = 0; i < kInstLen[1]; ++i) {
        const float ph = static_cast<float>(i) / static_cast<float>(kInstLen[1]);
        pcm[i] = static_cast<int8_t>((ph * 2.0f - 1.0f) * 100.0f);
    }
    pcm += kInstLen[1];
    // Inst 3: 50% square chord pad
    for (size_t i = 0; i < kInstLen[2]; ++i) {
        pcm[i] = (i < kInstLen[2] / 2) ? 85 : -85;
    }
    pcm += kInstLen[2];
    // Inst 4: decaying LFSR noise snare/hat
    uint32_t lfsr = 0xACE1u;
    for (size_t i = 0; i < kInstLen[3]; ++i) {
        lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
        const float env = 1.0f - static_cast<float>(i) / static_cast<float>(kInstLen[3]);
        pcm[i] = static_cast<int8_t>(((lfsr & 1u) ? 100.0f : -100.0f) * env);
    }

    return mod;
}

bool ModPlayer::Load(const uint8_t* mod_data, size_t mod_size) {
    loaded_ = false;
    if (!mod_data || mod_size < 1084u) return false;

    // Verify 4-channel ProTracker tag ("M.K.", "M!K!", "FLT4", "4CHN")
    const char* tag = reinterpret_cast<const char*>(mod_data + 1080);
    if (std::memcmp(tag, "M.K.", 4) != 0 && std::memcmp(tag, "M!K!", 4) != 0 &&
        std::memcmp(tag, "FLT4", 4) != 0 && std::memcmp(tag, "4CHN", 4) != 0) {
        return false;
    }

    song_length_ = std::max<uint8_t>(1, std::min<uint8_t>(128, mod_data[950]));
    std::memcpy(order_table_, mod_data + 952, 128);

    uint8_t max_pat = 0;
    for (int i = 0; i < 128; ++i) {
        if (order_table_[i] > max_pat) max_pat = order_table_[i];
    }
    num_patterns_ = static_cast<size_t>(max_pat) + 1u;
    const size_t pat_bytes = num_patterns_ * 1024u;
    if (1084u + pat_bytes > mod_size) return false;

    pattern_data_.assign(mod_data + 1084u, mod_data + 1084u + pat_bytes);

    size_t sample_off = 1084u + pat_bytes;
    for (int i = 0; i < 31; ++i) {
        const uint8_t* sh = mod_data + 20 + i * 30;
        Sample& s = samples_[i];
        s.length = static_cast<uint32_t>(ReadU16BE(sh + 22)) * 2u;
        s.volume = std::min<uint8_t>(64, sh[25]);
        s.repeat_start = static_cast<uint32_t>(ReadU16BE(sh + 26)) * 2u;
        s.repeat_len = static_cast<uint32_t>(ReadU16BE(sh + 28)) * 2u;
        s.pcm.clear();
        if (s.length > 0 && sample_off < mod_size) {
            const size_t avail = std::min<size_t>(s.length, mod_size - sample_off);
            s.pcm.resize(avail);
            std::memcpy(s.pcm.data(), mod_data + sample_off, avail);
            sample_off += avail;
        }
    }

    for (auto& ch : channels_) ch = Channel{};
    order_idx_ = 0;
    row_idx_ = 0;
    tick_idx_ = 0;
    speed_ = 6;
    bpm_ = 125;
    samples_per_tick_ = (kSampleRate * 2.5) / static_cast<double>(bpm_);
    tick_accum_ = 0.0;
    loaded_ = true;
    ProcessRow();
    return true;
}

void ModPlayer::UpdateChannelStep(Channel& ch, uint16_t period) {
    if (period == 0) {
        ch.step = 0.0;
        return;
    }
    const double freq = kAmigaPalClock / (2.0 * static_cast<double>(period));
    ch.step = freq / kSampleRate;
}

void ModPlayer::ProcessRow() {
    if (!loaded_ || num_patterns_ == 0) return;
    const uint8_t pat_idx = order_table_[order_idx_ % song_length_];
    if (pat_idx >= num_patterns_) return;
    const uint8_t* row_ptr = pattern_data_.data() + static_cast<size_t>(pat_idx) * 1024u + row_idx_ * 16u;

    for (int c = 0; c < 4; ++c) {
        const uint8_t* cell = row_ptr + c * 4;
        const uint8_t sample_num = static_cast<uint8_t>((cell[0] & 0xF0u) | ((cell[2] >> 4) & 0x0Fu));
        const uint16_t period = static_cast<uint16_t>(((cell[0] & 0x0Fu) << 8) | cell[1]);
        const uint8_t eff = cell[2] & 0x0Fu;
        const uint8_t param = cell[3];

        Channel& ch = channels_[c];
        if (sample_num >= 1 && sample_num <= 31) {
            ch.sample_idx = sample_num - 1;
            ch.volume = samples_[ch.sample_idx].volume;
        }
        if (period > 0) {
            ch.period = period;
            ch.phase = 0.0;
            UpdateChannelStep(ch, period);
        }
        ch.effect = eff;
        ch.effect_param = param;

        if (eff == 0xC) { // Set volume
            ch.volume = std::min<uint8_t>(64, param);
        } else if (eff == 0xF && param > 0) { // Set speed/BPM
            if (param < 32) {
                speed_ = param;
            } else {
                bpm_ = param;
                samples_per_tick_ = (kSampleRate * 2.5) / static_cast<double>(bpm_);
            }
        }
    }
}

void ModPlayer::AdvanceTick() {
    ++tick_idx_;
    if (tick_idx_ >= speed_) {
        tick_idx_ = 0;
        ++row_idx_;
        if (row_idx_ >= 64) {
            row_idx_ = 0;
            order_idx_ = (order_idx_ + 1) % song_length_;
        }
        ProcessRow();
    } else {
        // Handle arpeggio (effect 0xy) on non-zero ticks
        for (auto& ch : channels_) {
            if (ch.effect == 0x0 && ch.effect_param != 0 && ch.period > 0) {
                const int step = tick_idx_ % 3;
                const int semis = (step == 1) ? (ch.effect_param >> 4)
                                : (step == 2) ? (ch.effect_param & 0x0Fu) : 0;
                const uint16_t arp_period = static_cast<uint16_t>(
                    std::max(113.0, static_cast<double>(ch.period) / std::pow(2.0, semis / 12.0)));
                UpdateChannelStep(ch, arp_period);
            }
        }
    }
}

void ModPlayer::RenderStereoFloat(float* out_stereo, size_t frames, float gain) {
    if (!loaded_) {
        std::memset(out_stereo, 0, frames * 2u * sizeof(float));
        return;
    }

    // Classic Amiga stereo panning (L, R, R, L) with gentle crossfeed
    static constexpr float kPanL[4] = {0.82f, 0.28f, 0.28f, 0.82f};
    static constexpr float kPanR[4] = {0.28f, 0.82f, 0.82f, 0.28f};

    for (size_t i = 0; i < frames; ++i) {
        tick_accum_ += 1.0;
        if (tick_accum_ >= samples_per_tick_) {
            tick_accum_ -= samples_per_tick_;
            AdvanceTick();
        }

        float mix_l = 0.0f;
        float mix_r = 0.0f;
        for (int c = 0; c < 4; ++c) {
            Channel& ch = channels_[c];
            if (ch.sample_idx < 0 || ch.step <= 0.0) continue;
            const Sample& s = samples_[ch.sample_idx];
            if (s.pcm.empty()) continue;

            const size_t idx = static_cast<size_t>(ch.phase);
            if (idx < s.pcm.size()) {
                const float sample = (static_cast<float>(s.pcm[idx]) / 128.0f) * (static_cast<float>(ch.volume) / 64.0f);
                mix_l += sample * kPanL[c];
                mix_r += sample * kPanR[c];
                ch.phase += ch.step;
                if (s.repeat_len > 2u && ch.phase >= static_cast<double>(s.repeat_start + s.repeat_len)) {
                    ch.phase = static_cast<double>(s.repeat_start) +
                               std::fmod(ch.phase - static_cast<double>(s.repeat_start),
                                         static_cast<double>(s.repeat_len));
                }
            }
        }

        out_stereo[i * 2 + 0] = std::clamp(mix_l * gain * 0.5f, -0.95f, 0.95f);
        out_stereo[i * 2 + 1] = std::clamp(mix_r * gain * 0.5f, -0.95f, 0.95f);
    }
}

TrackerAudio::~TrackerAudio() {
    Stop();
}

void* TrackerAudio::ThreadEntry(void* arg) {
    static_cast<TrackerAudio*>(arg)->RunLoop();
    return nullptr;
}

bool TrackerAudio::Start(const uint8_t* mod_data, size_t mod_size) {
    if (running_.load()) return true;

    if (mod_data && mod_size >= 1084u) {
        if (!player_.Load(mod_data, mod_size)) {
            owned_mod_ = BuildDefaultCracktroMod();
            player_.Load(owned_mod_.data(), owned_mod_.size());
        }
    } else {
        owned_mod_ = BuildDefaultCracktroMod();
        player_.Load(owned_mod_.data(), owned_mod_.size());
    }

#ifdef __ORBIS__
    // Match Gears of War 2 PS4 sceAudioOut pattern exactly.
    const int32_t rc = sceAudioOutInit();
    if (rc < 0 && static_cast<uint32_t>(rc) != ORBIS_AUDIO_OUT_ERROR_ALREADY_INIT) {
        return false;
    }
    audio_port_ = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM,
                                  ORBIS_AUDIO_OUT_PORT_TYPE_MAIN,
                                  0,
                                  kAudioBlockSamples,
                                  48000,
                                  ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_STEREO);
    if (audio_port_ < 0) {
        return false;
    }
    int32_t vols[2] = {0x8000, 0x8000};
    sceAudioOutSetVolume(audio_port_, 0x3, vols);

    running_.store(true);
    auto* th = new OrbisPthread{};
    if (scePthreadCreate(th, nullptr, &TrackerAudio::ThreadEntry, this, "orbis-prov-audio") != 0) {
        delete th;
        running_.store(false);
        sceAudioOutClose(audio_port_);
        audio_port_ = -1;
        return false;
    }
    thread_handle_ = th;
    thread_started_ = true;
    return true;
#else
    running_.store(true);
    auto* th = new pthread_t{};
    if (pthread_create(th, nullptr, &TrackerAudio::ThreadEntry, this) != 0) {
        delete th;
        running_.store(false);
        return false;
    }
    thread_handle_ = th;
    thread_started_ = true;
    return true;
#endif
}

void TrackerAudio::Stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (thread_started_ && thread_handle_) {
#ifdef __ORBIS__
        auto* th = static_cast<OrbisPthread*>(thread_handle_);
        scePthreadJoin(*th, nullptr);
        delete th;
#else
        auto* th = static_cast<pthread_t*>(thread_handle_);
        pthread_join(*th, nullptr);
        delete th;
#endif
        thread_handle_ = nullptr;
        thread_started_ = false;
    }
#ifdef __ORBIS__
    if (audio_port_ >= 0) {
        sceAudioOutOutput(audio_port_, nullptr); // Drain port cleanly
        sceAudioOutClose(audio_port_);
        audio_port_ = -1;
    }
#endif
}

void TrackerAudio::RunLoop() {
    float buf[2][kAudioBlockSamples * 2];
    uint32_t idx = 0;

    while (running_.load()) {
        float* cur = buf[idx & 1u];
        if (muted_.load()) {
            std::memset(cur, 0, sizeof(buf[0]));
        } else {
            player_.RenderStereoFloat(cur, kAudioBlockSamples, 0.35f);
        }
#ifdef __ORBIS__
        if (audio_port_ >= 0) {
            sceAudioOutOutput(audio_port_, cur);
        }
#else
        usleep(5333); // 256 / 48000 s
#endif
        ++idx;
    }
}

} // namespace orbis_provisioner
