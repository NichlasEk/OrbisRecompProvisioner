#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "OrbisRecompProvisioner/Provisioner.h"

namespace orbis_provisioner {

enum class ProvisionerPhase : uint32_t {
    kWaitingForUpload = 0,
    kReceivingFile    = 1,
    kExtracting       = 2,
    kVerifying        = 3,
    kBuildingFpkg     = 4,
    kInstallingFpkg   = 5,
    kComplete         = 6,
    kError            = 7
};

inline const char* PhaseToString(ProvisionerPhase p) {
    switch (p) {
        case ProvisionerPhase::kWaitingForUpload: return "waiting";
        case ProvisionerPhase::kReceivingFile:    return "receiving";
        case ProvisionerPhase::kExtracting:       return "extracting";
        case ProvisionerPhase::kVerifying:        return "verifying";
        case ProvisionerPhase::kBuildingFpkg:     return "building_fpkg";
        case ProvisionerPhase::kInstallingFpkg:   return "installing_fpkg";
        case ProvisionerPhase::kComplete:         return "complete";
        case ProvisionerPhase::kError:            return "error";
    }
    return "unknown";
}

/// Thread-safe live state shared between the LAN HTTP server, the 60 FPS PS4 UI, and the main loop.
struct SharedProvisionerState {
    std::mutex mu;

    ProvisionerPhase phase = ProvisionerPhase::kWaitingForUpload;
    std::string      local_ip = "127.0.0.1";
    std::string      url = "http://127.0.0.1:8080";
    std::string      current_file;
    std::string      status_message = "Waiting for game data upload...";
    std::string      error_message;

    uint64_t bytes_received = 0;
    uint64_t bytes_total = 0;
    double   speed_mbps = 0.0;
    double   progress = 0.0; // 0.0 .. 1.0

    VerificationReport verification;

    std::atomic<bool> stop_requested{false};
    std::atomic<bool> provisioning_done{false};
    std::atomic<bool> audio_muted{false};
};

} // namespace orbis_provisioner
