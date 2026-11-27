#include "OrbisRecompProvisioner/Provisioner.h"

#include "cracktro_ui.h"
#include "fpkg_builder.h"
#include "fs_utils.h"
#include "http_server.h"
#include "pad_input.h"
#include "provisioner_state.h"
#include "sha256.h"
#include "tracker_audio.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <unistd.h>

namespace orbis_provisioner {

namespace {

std::string LowerHex(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::string Provisioner_ResolveDataRoot(const GameManifest& manifest) {
    if (!manifest.data_root.empty()) {
        return manifest.data_root;
    }
    return "/data/recomp/" + manifest.title_id;
}

VerificationReport Provisioner_VerifyGameData(const GameManifest& manifest) {
    VerificationReport report;
    const std::string root = Provisioner_ResolveDataRoot(manifest);
    report.files.reserve(manifest.required_files.size());

    bool all_required_ok = true;
    for (const auto& req : manifest.required_files) {
        FileVerifyStatus st;
        st.relative_path = req.relative_path;

        if (!req.optional) {
            ++report.required_count;
        }

        const std::string full = JoinPath(root, req.relative_path);
        uint64_t sz = 0;
        if (GetFileSize(full, sz)) {
            st.present = true;
            st.actual_size = sz;
            st.size_ok = (req.expected_size == 0) ? (sz > 0) : (sz == req.expected_size);
            if (!req.expected_sha256.empty()) {
                if (st.size_ok && Sha256::HashFileHex(full, st.actual_sha256)) {
                    st.hash_ok = (LowerHex(st.actual_sha256) == LowerHex(req.expected_sha256));
                } else {
                    st.hash_ok = false;
                }
            } else {
                st.hash_ok = true;
            }
        }

        const bool file_ok = st.present && st.size_ok && st.hash_ok;
        if (!req.optional) {
            if (file_ok) {
                ++report.verified_count;
            } else {
                all_required_ok = false;
            }
        }
        report.files.push_back(std::move(st));
    }

    report.all_ok = all_required_ok;
    return report;
}

bool Provisioner_EnsureGameData(const GameManifest& manifest) {
    // Fast path: if all required files already exist and pass size/SHA-256 checks,
    // return true immediately so the game boots with zero delay.
    VerificationReport initial = Provisioner_VerifyGameData(manifest);
    if (initial.all_ok) {
        return true;
    }

    const std::string data_root = Provisioner_ResolveDataRoot(manifest);
    EnsureDirectoryExists(data_root);

    SharedProvisionerState state;
    state.verification = std::move(initial);
    state.local_ip = DetectLocalIpv4Address();
    state.url = "http://" + state.local_ip + ":" + std::to_string(manifest.http_port);

    auto on_data_updated = [&]() {
        {
            std::lock_guard<std::mutex> lk(state.mu);
            state.phase = ProvisionerPhase::kVerifying;
            state.status_message = "Verifying game data integrity (SHA-256)...";
        }

        VerificationReport rep = Provisioner_VerifyGameData(manifest);
        const bool verified = rep.all_ok;
        {
            std::lock_guard<std::mutex> lk(state.mu);
            state.verification = std::move(rep);
            if (!verified) {
                state.phase = ProvisionerPhase::kWaitingForUpload;
                state.status_message = "Waiting for remaining required files...";
                return;
            }
            state.progress = 1.0;
        }

        if (manifest.completion_mode == CompletionMode::kBuildAndInstallMinimalFpkg) {
            {
                std::lock_guard<std::mutex> lk(state.mu);
                state.phase = ProvisionerPhase::kBuildingFpkg;
                state.status_message = "Building minimal game fPKG...";
            }
            std::string pkg_path;
            std::string err;
            if (!BuildMinimalGameFpkg(manifest, pkg_path, err)) {
                std::lock_guard<std::mutex> lk(state.mu);
                state.phase = ProvisionerPhase::kError;
                state.error_message = err;
                return;
            }

            {
                std::lock_guard<std::mutex> lk(state.mu);
                state.phase = ProvisionerPhase::kInstallingFpkg;
                state.status_message = "Installing minimal fPKG via GoldHEN RPI...";
            }
            if (!TriggerGoldHenRpiInstall(manifest.pkg_config.rpi_host,
                                          manifest.pkg_config.rpi_port,
                                          pkg_path,
                                          err)) {
                RemoveFileIfExists(pkg_path);
                std::lock_guard<std::mutex> lk(state.mu);
                state.phase = ProvisionerPhase::kError;
                state.error_message = err;
                return;
            }
            // Delete temporary .pkg after confirmed installation to avoid wasting storage.
            RemoveFileIfExists(pkg_path);
        }

        {
            std::lock_guard<std::mutex> lk(state.mu);
            state.phase = ProvisionerPhase::kComplete;
            state.status_message = "All game data verified! Launching game...";
            state.error_message.clear();
        }
        state.provisioning_done.store(true);
    };

    LanHttpServer server(manifest, data_root, state, on_data_updated);
    if (!server.Start()) {
        std::fprintf(stderr, "[OrbisRecompProvisioner] Failed to bind HTTP server on port %u\n",
                     manifest.http_port);
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(state.mu);
        state.url = "http://" + state.local_ip + ":" + std::to_string(server.BoundPort());
    }

    CracktroUi ui;
    ui.Init(state.url);

    PadInput pad;
    pad.Init();

    TrackerAudio audio;
    audio.Start(manifest.tracker_mod_data, manifest.tracker_mod_size, manifest.tracker_mod_path);

    std::printf("[OrbisRecompProvisioner] Active at %s (TitleID=%s, DataRoot=%s)\n",
                state.url.c_str(), manifest.title_id.c_str(), data_root.c_str());

    const auto start_time = std::chrono::steady_clock::now();
    bool success = false;

    while (!state.stop_requested.load()) {
        const PadActions actions = pad.Poll();
        if (actions.toggle_mute) {
            const bool next_muted = !state.audio_muted.load();
            state.audio_muted.store(next_muted);
            audio.SetMuted(next_muted);
        }
        if (actions.trigger_verify) {
            on_data_updated();
        }

        ui.RenderFrame(manifest, state);

        if (state.provisioning_done.load()) {
            pad.SetLightBar(34, 229, 139); // Green on verified completion
            // Render a few completion frames so the user sees the 100% green status
            for (int f = 0; f < 15; ++f) {
                ui.RenderFrame(manifest, state);
#ifndef __ORBIS__
                usleep(16666);
#endif
            }
            success = true;
            break;
        }

        if (manifest.timeout_ms > 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start_time).count();
            if (elapsed >= static_cast<long long>(manifest.timeout_ms)) {
                break;
            }
        }

#ifndef __ORBIS__
        usleep(16666); // ~60 FPS on host
#endif
    }

    // Clean teardown in reverse order so the game can take over audio, pad, video, and network.
    audio.Stop();
    pad.Shutdown();
    server.Stop();
    ui.Shutdown();
    return success;
}

} // namespace orbis_provisioner
