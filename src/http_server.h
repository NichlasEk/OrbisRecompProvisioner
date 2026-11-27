#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "OrbisRecompProvisioner/Provisioner.h"
#include "provisioner_state.h"

namespace orbis_provisioner {

/// Query the PS4's (or host's) active local IPv4 LAN address.
/// On Orbis: uses sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS) with getifaddrs() fallback.
std::string DetectLocalIpv4Address();

/// Embedded POSIX-socket LAN HTTP server (plain HTTP, default 0.0.0.0:8080).
/// Streams uploads directly to disk in 256 KB chunks without RAM buffering.
class LanHttpServer {
public:
    LanHttpServer(const GameManifest& manifest,
                  const std::string& data_root,
                  SharedProvisionerState& state,
                  std::function<void()> on_data_updated);
    ~LanHttpServer();

    bool Start();
    void Stop();
    uint16_t BoundPort() const { return bound_port_; }

private:
    void RunLoop();
    void HandleClient(int client_fd);
    void SendResponse(int fd, int status_code, const char* status_text,
                      const char* content_type, const std::string& body);
    std::string BuildStatusJson();
    bool HandleUploadRaw(int fd, const std::string& filename, uint64_t content_length,
                         const std::string& initial_body, std::string& out_error);
    bool HandleUploadMultipart(int fd, const std::string& boundary, uint64_t content_length,
                               const std::string& initial_body, std::string& out_error);
    bool FinalizeIngestedFile(const std::string& uploaded_path, const std::string& original_name,
                              std::string& out_error);

    static void* ThreadEntry(void* arg);

    const GameManifest&     manifest_;
    std::string             data_root_;
    SharedProvisionerState& state_;
    std::function<void()>   on_data_updated_;

    int               listen_fd_ = -1;
    uint16_t          bound_port_ = 0;
    std::atomic<bool> running_{false};
    bool              thread_started_ = false;
    void*             thread_handle_ = nullptr;
};

} // namespace orbis_provisioner
