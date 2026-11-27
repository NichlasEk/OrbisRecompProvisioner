#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace orbis_provisioner {

/// Generate a valid 4-channel ProTracker "M.K." .mod binary in memory
/// (catchy cracktro chiptune loop) used when the manifest provides no custom .mod.
std::vector<uint8_t> BuildDefaultCracktroMod();

/// Self-contained 4-channel ProTracker .mod synthesizer & mixer (48 kHz stereo float).
class ModPlayer {
public:
    bool Load(const uint8_t* mod_data, size_t mod_size);
    /// Render interleaved stereo float samples (frames * 2 floats) into out_stereo.
    void RenderStereoFloat(float* out_stereo, size_t frames, float gain = 0.35f);
    bool IsLoaded() const { return loaded_; }

private:
    struct Sample {
        uint32_t length = 0;
        uint8_t  volume = 64;
        uint32_t repeat_start = 0;
        uint32_t repeat_len = 0;
        std::vector<int8_t> pcm;
    };

    struct Channel {
        int      sample_idx = -1;
        uint16_t period = 0;
        uint8_t  volume = 64;
        uint8_t  effect = 0;
        uint8_t  effect_param = 0;
        double   phase = 0.0;
        double   step = 0.0;
    };

    void AdvanceTick();
    void ProcessRow();
    void UpdateChannelStep(Channel& ch, uint16_t period);

    bool                 loaded_ = false;
    uint8_t              song_length_ = 1;
    uint8_t              order_table_[128]{};
    Sample               samples_[31]{};
    std::vector<uint8_t> pattern_data_; // 1024 bytes per pattern
    size_t               num_patterns_ = 0;

    Channel  channels_[4]{};
    int      order_idx_ = 0;
    int      row_idx_ = 0;
    int      tick_idx_ = 0;
    int      speed_ = 6;
    int      bpm_ = 125;
    double   samples_per_tick_ = 960.0;
    double   tick_accum_ = 0.0;
};

/// Dedicated PS4 sceAudioOut tracker playback thread (48 kHz stereo float, 256-sample blocks).
/// Mirrors Gears of War 2 PS4 sceAudioOutInit/Open/SetVolume/Output/Close lifecycle.
class TrackerAudio {
public:
    TrackerAudio() = default;
    ~TrackerAudio();

    /// Start looping tracker playback on a dedicated thread.
    /// Priority: tracker_mod_path (if readable) -> mod_data -> built-in 4-pattern cracktro .mod.
    bool Start(const uint8_t* mod_data = nullptr, size_t mod_size = 0,
               const std::string& mod_path = {});

    /// Stop playback, drain audio port, and call sceAudioOutClose cleanly.
    void Stop();

    void SetMuted(bool muted) { muted_.store(muted); }
    bool IsRunning() const { return running_.load(); }

private:
    void RunLoop();
    static void* ThreadEntry(void* arg);

    ModPlayer            player_;
    std::vector<uint8_t> owned_mod_;
    std::atomic<bool>    running_{false};
    std::atomic<bool>    muted_{false};
    bool                 thread_started_ = false;
    void*                thread_handle_ = nullptr;
    int32_t              audio_port_ = -1;
};

} // namespace orbis_provisioner
