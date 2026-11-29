#include "lan_socket.h"
#include "http_server.h"
#include "archive_extract.h"
#include "fs_utils.h"
#include "web_ui.h"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

#ifdef __ORBIS__
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>
#else
#include <pthread.h>
#endif

namespace orbis_provisioner {

namespace {

constexpr size_t kStreamBufferSize = 256u * 1024u;

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

std::string UrlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() &&
            std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
            char hex[3] = {in[i + 1], in[i + 2], '\0'};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            i += 2;
        } else if (in[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool SendAll(int fd, const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    while (len > 0) {
        const ssize_t n = lan::send(fd, p, len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

} // namespace

std::string DetectLocalIpv4Address() {
#ifdef __ORBIS__
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
    if (sceNetCtlInit() >= 0) {
        OrbisNetCtlInfo info{};
        if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) == 0 && info.ip_address[0] != '\0' && std::strcmp(info.ip_address,"127.0.0.1") != 0) {
            return std::string(info.ip_address);
        }
    }
    // Connecting a UDP socket selects a local interface without transmitting a packet.
    sceNetInit();
    const int route = lan::socket(AF_INET, SOCK_DGRAM, 0);
    if (route >= 0) {
        sockaddr_in dst{}; dst.sin_family=AF_INET; dst.sin_port=htons(5353);
        inet_pton(AF_INET,"224.0.0.251",&dst.sin_addr);
        auto address=lan::address(reinterpret_cast<sockaddr*>(&dst));
        socklen_t len=sizeof(dst);
        char ip[INET_ADDRSTRLEN]{};
        bool found=sceNetConnect(route,&address,sizeof(address))==0 &&
            lan::getsockname(route,reinterpret_cast<sockaddr*>(&dst),&len)==0 &&
            inet_ntop(AF_INET,&dst.sin_addr,ip,sizeof(ip)) && dst.sin_addr.s_addr!=0;
        lan::close(route);
        if (found) return ip;
    }
    return "127.0.0.1";
#else
    struct ifaddrs* ifa = nullptr;
    std::string fallback = "127.0.0.1";
    if (getifaddrs(&ifa) == 0 && ifa != nullptr) {
        for (struct ifaddrs* p = ifa; p != nullptr; p = p->ifa_next) {
            if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
            char ip[INET_ADDRSTRLEN]{};
            auto* sin = reinterpret_cast<struct sockaddr_in*>(p->ifa_addr);
            if (inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip))) {
                std::string s(ip);
                if (s != "127.0.0.1" && s.rfind("169.254.", 0) != 0) {
                    freeifaddrs(ifa);
                    return s;
                }
            }
        }
        freeifaddrs(ifa);
    }
    return fallback;
#endif
}

LanHttpServer::LanHttpServer(const GameManifest& manifest,
                             const std::string& data_root,
                             SharedProvisionerState& state,
                             std::function<void()> on_data_updated)
    : manifest_(manifest),
      data_root_(data_root),
      state_(state),
      on_data_updated_(std::move(on_data_updated)) {}

LanHttpServer::~LanHttpServer() {
    Stop();
}

void* LanHttpServer::ThreadEntry(void* arg) {
    static_cast<LanHttpServer*>(arg)->RunLoop();
    return nullptr;
}

bool LanHttpServer::Start() {
    if (running_.load()) return true;

#ifdef __ORBIS__
    sceNetInit();
#endif

    listen_fd_ = lan::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        return false;
    }

    int opt = 1;
    lan::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(manifest_.http_port);

    if (lan::bind(listen_fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        lan::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    struct sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (lan::getsockname(listen_fd_, reinterpret_cast<struct sockaddr*>(&bound), &blen) == 0) {
        bound_port_ = ntohs(bound.sin_port);
    } else {
        bound_port_ = manifest_.http_port;
    }

    if (lan::listen(listen_fd_, 8) < 0) {
        lan::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    running_.store(true);
#ifdef __ORBIS__
    auto* th = new OrbisPthread{};
    if (scePthreadCreate(th, nullptr, &LanHttpServer::ThreadEntry, this, "orbis-prov-http") != 0) {
        delete th;
        running_.store(false);
        lan::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    thread_handle_ = th;
#else
    auto* th = new pthread_t{};
    if (pthread_create(th, nullptr, &LanHttpServer::ThreadEntry, this) != 0) {
        delete th;
        running_.store(false);
        lan::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    thread_handle_ = th;
#endif
    thread_started_ = true;
    return true;
}

void LanHttpServer::Stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (listen_fd_ >= 0) {
        lan::shutdown(listen_fd_, SHUT_RDWR);
        lan::close(listen_fd_);
        listen_fd_ = -1;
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
}

void LanHttpServer::RunLoop() {
    while (running_.load()) {
#ifndef __ORBIS__
        struct pollfd pfd{};
        pfd.fd = listen_fd_;
        pfd.events = POLLIN;
        const int pr = poll(&pfd, 1, 200);
        if (pr <= 0) {
            continue;
        }
        if ((pfd.revents & POLLIN) == 0) {
            continue;
        }
#endif
        struct sockaddr_in client_addr{};
        socklen_t clen = sizeof(client_addr);
        const int cfd = lan::accept(listen_fd_, reinterpret_cast<struct sockaddr*>(&client_addr), &clen);
        if (cfd < 0) {
            continue;
        }
        HandleClient(cfd);
        lan::close(cfd);
    }
}

void LanHttpServer::SendResponse(int fd, int status_code, const char* status_text,
                                 const char* content_type, const std::string& body) {
    const std::string hdr =
        "HTTP/1.1 " + std::to_string(status_code) + " " + status_text + "\r\n"
        "Content-Type: " + std::string(content_type) + "\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "Cache-Control: no-store\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Connection: close\r\n\r\n";
    SendAll(fd, hdr.data(), hdr.size());
    if (!body.empty()) {
        SendAll(fd, body.data(), body.size());
    }
}

std::string LanHttpServer::BuildStatusJson() {
    std::lock_guard<std::mutex> lk(state_.mu);
    char num_buf[64];
    std::string out;
    out.reserve(1024);
    out += "{\"state\":\"";
    out += PhaseToString(state_.phase);
    out += "\",\"title\":\"";
    out += JsonEscape(manifest_.title);
    out += "\",\"titleId\":\"";
    out += JsonEscape(manifest_.title_id);
    out += "\",\"url\":\"";
    out += JsonEscape(state_.url);
    out += "\",\"instructionsSv\":\"";
    out += JsonEscape(manifest_.instructions_sv);
    out += "\",\"instructionsEn\":\"";
    out += JsonEscape(manifest_.instructions_en);
    out += "\",\"currentFile\":\"";
    out += JsonEscape(state_.current_file);
    out += "\",\"message\":\"";
    out += JsonEscape(state_.status_message);
    out += "\",\"error\":\"";
    out += JsonEscape(state_.error_message);
    out += "\",\"bytesReceived\":";
    out += std::to_string(state_.bytes_received);
    out += ",\"bytesTotal\":";
    out += std::to_string(state_.bytes_total);
    std::snprintf(num_buf, sizeof(num_buf), ",\"speedMBps\":%.3f,\"progress\":%.4f",
                  state_.speed_mbps, state_.progress);
    out += num_buf;
    out += ",\"verifiedFiles\":";
    out += std::to_string(state_.verification.verified_count);
    out += ",\"totalFiles\":";
    out += std::to_string(state_.verification.required_count);
    out += ",\"files\":[";
    for (size_t i = 0; i < state_.verification.files.size(); ++i) {
        const auto& f = state_.verification.files[i];
        uint64_t expected_sz = 0;
        if (i < manifest_.required_files.size()) {
            expected_sz = manifest_.required_files[i].expected_size;
        }
        if (i > 0) out += ",";
        out += "{\"path\":\"";
        out += JsonEscape(f.relative_path);
        out += "\",\"present\":";
        out += (f.present ? "true" : "false");
        out += ",\"sizeOk\":";
        out += (f.size_ok ? "true" : "false");
        out += ",\"hashOk\":";
        out += (f.hash_ok ? "true" : "false");
        out += ",\"actualSize\":";
        out += std::to_string(f.actual_size);
        out += ",\"expectedSize\":";
        out += std::to_string(expected_sz);
        out += "}";
    }
    out += "]}";
    return out;
}

void LanHttpServer::HandleClient(int client_fd) {
    // Read HTTP request headers (up to 32 KB).
    std::string req;
    req.reserve(4096);
    char tmp[4096];
    size_t hdr_end = std::string::npos;
    while (req.size() < 32768u) {
        const ssize_t n = lan::recv(client_fd, tmp, sizeof(tmp), 0);
        if (n <= 0) break;
        req.append(tmp, static_cast<size_t>(n));
        hdr_end = req.find("\r\n\r\n");
        if (hdr_end != std::string::npos) break;
    }
    if (hdr_end == std::string::npos) {
        return;
    }

    const std::string header_block = req.substr(0, hdr_end);
    const std::string initial_body = req.substr(hdr_end + 4);

    // Parse request line ("METHOD TARGET HTTP/1.1")
    const size_t first_eol = header_block.find("\r\n");
    const std::string req_line = header_block.substr(0, first_eol);
    std::string method, target;
    {
        const size_t sp1 = req_line.find(' ');
        if (sp1 != std::string::npos) {
            method = req_line.substr(0, sp1);
            const size_t sp2 = req_line.find(' ', sp1 + 1);
            target = (sp2 != std::string::npos) ? req_line.substr(sp1 + 1, sp2 - sp1 - 1)
                                                : req_line.substr(sp1 + 1);
        }
    }

    // Parse headers
    uint64_t content_length = 0;
    std::string content_type;
    std::string x_filename;
    bool expect_100 = false;

    size_t pos = (first_eol == std::string::npos) ? header_block.size() : (first_eol + 2);
    while (pos < header_block.size()) {
        size_t eol = header_block.find("\r\n", pos);
        if (eol == std::string::npos) eol = header_block.size();
        const std::string line = header_block.substr(pos, eol - pos);
        pos = eol + 2;
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = ToLower(Trim(line.substr(0, colon)));
        const std::string val = Trim(line.substr(colon + 1));
        if (key == "content-length") {
            content_length = std::strtoull(val.c_str(), nullptr, 10);
        } else if (key == "content-type") {
            content_type = val;
        } else if (key == "x-filename") {
            x_filename = UrlDecode(val);
        } else if (key == "expect" && ToLower(val).find("100-continue") != std::string::npos) {
            expect_100 = true;
        }
    }

    if (expect_100) {
        const char* cont = "HTTP/1.1 100 Continue\r\n\r\n";
        SendAll(client_fd, cont, std::strlen(cont));
    }

    // Strip query string for routing, but check ?filename= fallback.
    std::string path = target;
    const size_t qpos = target.find('?');
    if (qpos != std::string::npos) {
        path = target.substr(0, qpos);
        const std::string qs = target.substr(qpos + 1);
        const size_t fn = qs.find("filename=");
        if (fn != std::string::npos && x_filename.empty()) {
            const size_t amp = qs.find('&', fn + 9);
            x_filename = UrlDecode(qs.substr(fn + 9, amp == std::string::npos ? std::string::npos : (amp - fn - 9)));
        }
    }

    if (method == "OPTIONS") {
        SendResponse(client_fd, 204, "No Content", "text/plain", "");
        return;
    }

    if (method == "GET" && (path == "/" || path == "/index.html")) {
        SendResponse(client_fd, 200, "OK", "text/html; charset=utf-8", manifest_.installer_html.empty() ? kEmbeddedWebUiHtml : manifest_.installer_html);
        return;
    }

    if (method == "GET" && path == "/status") {
        SendResponse(client_fd, 200, "OK", "application/json", BuildStatusJson());
        return;
    }

    if (!manifest_.single_file_upload && method == "POST" && path == "/verify") {
        if (on_data_updated_) on_data_updated_();
        SendResponse(client_fd, 200, "OK", "application/json", BuildStatusJson());
        return;
    }

    if (method == "POST" && path == "/upload") {
        if (manifest_.single_file_upload &&
            (manifest_.required_files.size() != 1 || x_filename != manifest_.required_files[0].relative_path ||
             content_length != manifest_.required_files[0].expected_size ||
             content_type != "application/octet-stream")) {
            SendResponse(client_fd, 400, "Bad Request", "application/json",
                         R"({"error":"Expected the supported raw disc image"})");
            return;
        }
        std::string err;
        bool ok = false;
        const std::string ct_low = ToLower(content_type);
        const size_t bpos = ct_low.find("boundary=");
        if (ct_low.find("multipart/form-data") != std::string::npos && bpos != std::string::npos) {
            std::string boundary = content_type.substr(bpos + 9);
            if (!boundary.empty() && boundary.front() == '"' && boundary.back() == '"') {
                boundary = boundary.substr(1, boundary.size() - 2);
            }
            const size_t semi = boundary.find(';');
            if (semi != std::string::npos) boundary = Trim(boundary.substr(0, semi));
            ok = HandleUploadMultipart(client_fd, boundary, content_length, initial_body, err);
        } else {
            ok = HandleUploadRaw(client_fd, x_filename, content_length, initial_body, err);
        }

        if (!ok) {
            {
                std::lock_guard<std::mutex> lk(state_.mu);
                state_.phase = ProvisionerPhase::kError;
                state_.error_message = err;
            }
            SendResponse(client_fd, 400, "Bad Request", "application/json",
                         "{\"ok\":false,\"error\":\"" + JsonEscape(err) + "\"}");
            return;
        }

        if (on_data_updated_) {
            on_data_updated_();
        }
        SendResponse(client_fd, 200, "OK", "application/json", BuildStatusJson());
        return;
    }

    SendResponse(client_fd, 404, "Not Found", "text/plain", "Not Found");
}

bool LanHttpServer::HandleUploadRaw(int fd, const std::string& filename, uint64_t content_length,
                                    const std::string& initial_body, std::string& out_error) {
    const std::string clean = SanitizeRelativePath(filename.empty() ? "upload.bin" : filename);
    if (clean.empty()) {
        out_error = "Invalid or unsafe upload filename";
        return false;
    }

    const bool will_extract =
        (HasFlag(manifest_.ingest_flags, IngestFlags::kExtractXiso) &&
         (HasExtensionIgnoreCase(clean, ".iso") || HasExtensionIgnoreCase(clean, ".xiso"))) ||
        (HasFlag(manifest_.ingest_flags, IngestFlags::kExtractZip) &&
         HasExtensionIgnoreCase(clean, ".zip"));

    const std::string target_path = will_extract
        ? JoinPath(data_root_, ".staging_upload.tmp")
        : JoinPath(data_root_, clean + (manifest_.single_file_upload ? ".part" : ""));

    if (!EnsureParentDirectory(target_path)) {
        out_error = "Failed to create target directory";
        return false;
    }

    FILE* fp = std::fopen(target_path.c_str(), "wb");
    if (!fp) {
        out_error = "Unable to open destination file: " + target_path;
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(state_.mu);
        state_.phase = ProvisionerPhase::kReceivingFile;
        state_.current_file = clean;
        state_.bytes_received = 0;
        state_.bytes_total = content_length;
        state_.progress = 0.0;
        state_.speed_mbps = 0.0;
        state_.error_message.clear();
        state_.status_message = "Receiving " + clean;
    }

    const auto start_tp = std::chrono::steady_clock::now();
    uint64_t received = 0;

    auto write_chunk = [&](const void* data, size_t len) -> bool {
        if (len == 0) return true;
        if (std::fwrite(data, 1, len, fp) != len) {
            out_error = "Disk write failed for " + clean;
            return false;
        }
        received += len;
        const auto now = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(now - start_tp).count();
        std::lock_guard<std::mutex> lk(state_.mu);
        state_.bytes_received = received;
        state_.speed_mbps = (sec > 0.01) ? (static_cast<double>(received) / (1024.0 * 1024.0) / sec) : 0.0;
        state_.progress = (content_length > 0)
            ? std::min(1.0, static_cast<double>(received) / static_cast<double>(content_length))
            : 0.0;
        return true;
    };

    if (!initial_body.empty()) {
        const size_t take = (content_length > 0 && initial_body.size() > content_length)
            ? static_cast<size_t>(content_length)
            : initial_body.size();
        if (!write_chunk(initial_body.data(), take)) {
            std::fclose(fp);
            RemoveFileIfExists(target_path);
            return false;
        }
    }

    std::vector<uint8_t> buf(kStreamBufferSize);
    while (received < content_length && running_.load()) {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(buf.size(), content_length - received));
        const ssize_t n = lan::recv(fd, buf.data(), want, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            std::fclose(fp);
            RemoveFileIfExists(target_path);
            out_error = "Connection closed before upload finished";
            return false;
        }
        if (!write_chunk(buf.data(), static_cast<size_t>(n))) {
            std::fclose(fp);
            RemoveFileIfExists(target_path);
            return false;
        }
    }

    if (std::fclose(fp) != 0 || received != content_length) {
        RemoveFileIfExists(target_path);
        out_error = "Incomplete write";
        return false;
    }
    if (manifest_.single_file_upload && std::rename(target_path.c_str(),JoinPath(data_root_,clean).c_str()) != 0) {
        RemoveFileIfExists(target_path);
        out_error = "Cannot publish upload";
        return false;
    }
    if (will_extract) {
        const bool ok = FinalizeIngestedFile(target_path, clean, out_error);
        RemoveFileIfExists(target_path);
        return ok;
    }
    return true;
}

bool LanHttpServer::HandleUploadMultipart(int fd, const std::string& boundary, uint64_t content_length,
                                          const std::string& initial_body, std::string& out_error) {
    // Stream multipart/form-data body to a staging file, extract filename from part header,
    // and stream the payload in 256 KB chunks without holding the file in RAM.
    const std::string delim = "--" + boundary;
    const std::string end_marker = "\r\n" + delim;

    std::string buf = initial_body;
    uint64_t total_read = initial_body.size();
    std::vector<uint8_t> rx(kStreamBufferSize);

    auto read_more = [&]() -> bool {
        if (total_read >= content_length) return false;
        const size_t want = static_cast<size_t>(std::min<uint64_t>(rx.size(), content_length - total_read));
        const ssize_t n = lan::recv(fd, rx.data(), want, 0);
        if (n <= 0) return false;
        buf.append(reinterpret_cast<const char*>(rx.data()), static_cast<size_t>(n));
        total_read += static_cast<uint64_t>(n);
        return true;
    };

    // Wait for part headers
    size_t part_hdr_end = std::string::npos;
    while ((part_hdr_end = buf.find("\r\n\r\n")) == std::string::npos) {
        if (buf.size() > 65536u || !read_more()) {
            out_error = "Malformed multipart header";
            return false;
        }
    }

    const std::string part_hdr = buf.substr(0, part_hdr_end);
    std::string filename = "upload.bin";
    const size_t fn_pos = part_hdr.find("filename=\"");
    if (fn_pos != std::string::npos) {
        const size_t fn_end = part_hdr.find('"', fn_pos + 10);
        if (fn_end != std::string::npos) {
            filename = part_hdr.substr(fn_pos + 10, fn_end - (fn_pos + 10));
        }
    }
    buf.erase(0, part_hdr_end + 4);

    const std::string clean = SanitizeRelativePath(filename);
    if (clean.empty()) {
        out_error = "Invalid multipart filename";
        return false;
    }

    const bool will_extract =
        (HasFlag(manifest_.ingest_flags, IngestFlags::kExtractXiso) &&
         (HasExtensionIgnoreCase(clean, ".iso") || HasExtensionIgnoreCase(clean, ".xiso"))) ||
        (HasFlag(manifest_.ingest_flags, IngestFlags::kExtractZip) &&
         HasExtensionIgnoreCase(clean, ".zip"));

    const std::string target_path = will_extract
        ? JoinPath(data_root_, ".staging_upload.tmp")
        : JoinPath(data_root_, clean);

    if (!EnsureParentDirectory(target_path)) {
        out_error = "Failed to create directory for multipart upload";
        return false;
    }
    FILE* fp = std::fopen(target_path.c_str(), "wb");
    if (!fp) {
        out_error = "Unable to open destination file";
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(state_.mu);
        state_.phase = ProvisionerPhase::kReceivingFile;
        state_.current_file = clean;
        state_.bytes_received = 0;
        state_.bytes_total = content_length;
        state_.error_message.clear();
    }

    const auto start_tp = std::chrono::steady_clock::now();
    uint64_t written = 0;
    const size_t keep_tail = end_marker.size() + 4;

    for (;;) {
        const size_t mpos = buf.find(end_marker);
        if (mpos != std::string::npos) {
            if (mpos > 0 && std::fwrite(buf.data(), 1, mpos, fp) != mpos) {
                std::fclose(fp);
                RemoveFileIfExists(target_path);
                out_error = "Disk write error";
                return false;
            }
            written += mpos;
            break;
        }
        if (buf.size() > keep_tail) {
            const size_t flush_len = buf.size() - keep_tail;
            if (std::fwrite(buf.data(), 1, flush_len, fp) != flush_len) {
                std::fclose(fp);
                RemoveFileIfExists(target_path);
                out_error = "Disk write error";
                return false;
            }
            buf.erase(0, flush_len);
            written += flush_len;
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_tp).count();
            std::lock_guard<std::mutex> lk(state_.mu);
            state_.bytes_received = written;
            state_.speed_mbps = (sec > 0.01) ? (static_cast<double>(written) / (1024.0 * 1024.0) / sec) : 0.0;
            state_.progress = (content_length > 0)
                ? std::min(1.0, static_cast<double>(total_read) / static_cast<double>(content_length))
                : 0.0;
        }
        if (!read_more()) {
            // Drain any remaining bytes if boundary wasn't seen
            if (!buf.empty()) {
                std::fwrite(buf.data(), 1, buf.size(), fp);
            }
            break;
        }
    }

    std::fclose(fp);
    if (will_extract) {
        const bool ok = FinalizeIngestedFile(target_path, clean, out_error);
        RemoveFileIfExists(target_path);
        return ok;
    }
    return true;
}

bool LanHttpServer::FinalizeIngestedFile(const std::string& uploaded_path,
                                         const std::string& original_name,
                                         std::string& out_error) {
    auto cb = [this](const std::string& file, uint64_t done, uint64_t total) {
        std::lock_guard<std::mutex> lk(state_.mu);
        state_.phase = ProvisionerPhase::kExtracting;
        state_.current_file = file;
        state_.bytes_received = done;
        state_.bytes_total = total;
        state_.progress = (total > 0) ? (static_cast<double>(done) / static_cast<double>(total)) : 1.0;
        state_.status_message = "Extracting " + file;
    };

    if (HasFlag(manifest_.ingest_flags, IngestFlags::kExtractXiso) &&
        (HasExtensionIgnoreCase(original_name, ".iso") || HasExtensionIgnoreCase(original_name, ".xiso"))) {
        if (IsXisoImage(uploaded_path)) {
            return ExtractXisoArchive(uploaded_path, data_root_, cb, out_error);
        }
        // Fallback: if raw placement is also allowed and it's not an XISO, keep it as raw file.
        if (HasFlag(manifest_.ingest_flags, IngestFlags::kRawPlacement)) {
            const std::string dst = JoinPath(data_root_, original_name);
            EnsureParentDirectory(dst);
            if (std::rename(uploaded_path.c_str(), dst.c_str()) == 0) {
                return true;
            }
        }
        out_error = "Uploaded ISO is not a valid XISO image";
        return false;
    }

    if (HasFlag(manifest_.ingest_flags, IngestFlags::kExtractZip) &&
        HasExtensionIgnoreCase(original_name, ".zip")) {
        return ExtractZipArchive(uploaded_path, data_root_, cb, out_error);
    }

    return true;
}

} // namespace orbis_provisioner
