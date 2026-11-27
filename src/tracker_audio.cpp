#include "tracker_audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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
    // Rich 4-pattern ProTracker "M.K." demoscene cracktro chiptune:
    //   Inst 1: 25% pulse lead
    //   Inst 2: saw/triangle bass
    //   Inst 3: 50% square chord pad (with Amiga 0xy arpeggios)
    //   Inst 4: crisp LFSR noise snare/hi-hat
    //   Inst 5: punchy pitch-swept synth kick
    constexpr size_t kNumPatterns = 4;
    constexpr size_t kInstLen[5] = {64, 64, 64, 256, 384}; // even byte lengths
    const size_t total_samples_bytes = kInstLen[0] + kInstLen[1] + kInstLen[2] + kInstLen[3] + kInstLen[4];
    const size_t total_size = 1084u + kNumPatterns * 1024u + total_samples_bytes;

    std::vector<uint8_t> mod(total_size, 0);
    std::memcpy(mod.data(), "ORBIS CRACKTRO V2", 17);

    const uint8_t vols[5] = {56, 52, 34, 42, 60};
    for (int i = 0; i < 5; ++i) {
        uint8_t* sh = mod.data() + 20 + i * 30;
        WriteU16BE(sh + 22, static_cast<uint16_t>(kInstLen[i] / 2));
        sh[24] = 0;
        sh[25] = vols[i];
        if (i < 3) {
            WriteU16BE(sh + 26, 0);
            WriteU16BE(sh + 28, static_cast<uint16_t>(kInstLen[i] / 2));
        } else {
            WriteU16BE(sh + 26, 0);
            WriteU16BE(sh + 28, 1); // one-shot drums
        }
    }

    mod[950] = 4;   // 4-pattern song order
    mod[951] = 127;
    mod[952] = 0;
    mod[953] = 1;
    mod[954] = 2;
    mod[955] = 3;
    std::memcpy(mod.data() + 1080, "M.K.", 4);

    // Energetic 4-part Amiga demoscene melody (E minor / G major / C major / D major)
    static constexpr uint16_t kLeads[4][16] = {
        // Pattern 0: Intro hook
        {320, 0, 254, 214, 190, 214, 254, 320, 360, 0, 320, 254, 240, 254, 320, 381},
        // Pattern 1: Main soaring theme
        {254, 214, 190, 160, 190, 214, 254, 285, 320, 285, 254, 214, 254, 320, 360, 320},
        // Pattern 2: High octave bridge
        {160, 0, 190, 214, 254, 214, 190, 160, 143, 160, 190, 214, 240, 214, 190, 254},
        // Pattern 3: Climax turnaround
        {190, 160, 143, 127, 143, 160, 190, 214, 254, 214, 190, 254, 285, 320, 360, 320}
    };
    static constexpr uint16_t kBass[8] = {
        640, 640, 508, 508, 762, 762, 678, 678
    };
    static constexpr uint16_t kArp[4] = { 320, 254, 381, 360 };
    static constexpr uint8_t  kArpParam[4] = { 0x37u, 0x47u, 0x47u, 0x47u };

    for (size_t p = 0; p < kNumPatterns; ++p) {
        uint8_t* pat = mod.data() + 1084u + p * 1024u;
        // Set crisp 132 BPM on row 0 of pattern 0
        if (p == 0) {
            WriteCell(pat, 0, 0, 1, kLeads[0][0], 0xF, 132);
        }
        for (int row = 0; row < 64; ++row) {
            // Channel 0: pulse lead
            const uint16_t lp = kLeads[p][(row / 2) % 16];
            if ((row % 2) == 0 && lp != 0 && !(p == 0 && row == 0)) {
                WriteCell(pat, row, 0, 1, lp, 0x0, 0x00);
            }
            // Channel 1: driving octave bass
            if ((row % 2) == 0) {
                const uint16_t base = kBass[(row / 8) % 8];
                const uint16_t bnote = ((row % 4) == 2) ? static_cast<uint16_t>(base / 2) : base;
                WriteCell(pat, row, 1, 2, bnote, 0x0, 0x00);
            }
            // Channel 2: classic C64/Amiga 0xy chord arpeggio
            if ((row % 8) == 0) {
                const int chord = (row / 16) % 4;
                WriteCell(pat, row, 2, 3, kArp[chord], 0x0, kArpParam[chord]);
            }
            // Channel 3: four-on-the-floor kick + snare/hat groove
            if ((row % 4) == 0) {
                WriteCell(pat, row, 3, 5, 320, 0x0, 0x00); // kick
            } else if ((row % 4) == 2) {
                WriteCell(pat, row, 3, 4, 200, 0x0, 0x00); // snare
            } else if (p >= 1 && (row % 2) == 1) {
                WriteCell(pat, row, 3, 4, 135, 0xC, 18);   // quiet hi-hat tick
            }
        }
    }

    int8_t* pcm = reinterpret_cast<int8_t*>(mod.data() + 1084u + kNumPatterns * 1024u);
    // Inst 1: 25% duty pulse wave
    for (size_t i = 0; i < kInstLen[0]; ++i) pcm[i] = (i < kInstLen[0] / 4) ? 105 : -75;
    pcm += kInstLen[0];
    // Inst 2: saw bass
    for (size_t i = 0; i < kInstLen[1]; ++i) {
        const float ph = static_cast<float>(i) / static_cast<float>(kInstLen[1]);
        pcm[i] = static_cast<int8_t>((ph * 2.0f - 1.0f) * 102.0f);
    }
    pcm += kInstLen[1];
    // Inst 3: 50% square pad
    for (size_t i = 0; i < kInstLen[2]; ++i) pcm[i] = (i < kInstLen[2] / 2) ? 85 : -85;
    pcm += kInstLen[2];
    // Inst 4: decaying LFSR noise snare/hat
    uint32_t lfsr = 0xACE1u;
    for (size_t i = 0; i < kInstLen[3]; ++i) {
        lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
        const float env = 1.0f - static_cast<float>(i) / static_cast<float>(kInstLen[3]);
        pcm[i] = static_cast<int8_t>(((lfsr & 1u) ? 105.0f : -105.0f) * env * env);
    }
    pcm += kInstLen[3];
    // Inst 5: punchy pitch-swept sine kick
    double kphase = 0.0;
    for (size_t i = 0; i < kInstLen[4]; ++i) {
        const double frac = static_cast<double>(i) / static_cast<double>(kInstLen[4]);
        const double env = std::pow(1.0 - frac, 1.6);
        kphase += 0.38 * (1.0 - frac * 0.72);
        pcm[i] = static_cast<int8_t>(std::sin(kphase) * 115.0 * env);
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

bool TrackerAudio::Start(const uint8_t* mod_data, size_t mod_size, const std::string& mod_path) {
    if (running_.load()) return true;

    bool loaded = false;
    if (!mod_path.empty()) {
        FILE* fp = std::fopen(mod_path.c_str(), "rb");
        if (fp) {
            if (fseeko(fp, 0, SEEK_END) == 0) {
                const off_t sz = ftello(fp);
                if (sz >= 1084 && sz <= 16 * 1024 * 1024 && fseeko(fp, 0, SEEK_SET) == 0) {
                    owned_mod_.resize(static_cast<size_t>(sz));
                    if (std::fread(owned_mod_.data(), 1, owned_mod_.size(), fp) == owned_mod_.size()) {
                        loaded = player_.Load(owned_mod_.data(), owned_mod_.size());
                    }
                }
            }
            std::fclose(fp);
        }
    }
    if (!loaded && mod_data && mod_size >= 1084u) {
        loaded = player_.Load(mod_data, mod_size);
    }
    if (!loaded) {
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
