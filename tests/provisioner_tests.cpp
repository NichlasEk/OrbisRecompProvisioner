#include "OrbisRecompProvisioner/Provisioner.h"

#include "archive_extract.h"
#include "cracktro_ui.h"
#include "fpkg_builder.h"
#include "fs_utils.h"
#include "http_server.h"
#include "qrcodegen.h"
#include "sha256.h"
#include "tracker_audio.h"

#include <arpa/inet.h>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace orbis_provisioner;

namespace {

std::string MakeTempDir(const char* name) {
    std::string dir = std::string("/tmp/orbis_prov_test_") + name + "_" + std::to_string(getpid());
    EnsureDirectoryExists(dir);
    return dir;
}

void WriteFileBytes(const std::string& path, const void* data, size_t len) {
    EnsureParentDirectory(path);
    FILE* fp = std::fopen(path.c_str(), "wb");
    assert(fp != nullptr);
    if (len > 0) {
        assert(std::fwrite(data, 1, len, fp) == len);
    }
    std::fclose(fp);
}

std::string ReadFileStr(const std::string& path) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    assert(fp != nullptr);
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    std::string s(static_cast<size_t>(sz), '\0');
    if (sz > 0) assert(std::fread(&s[0], 1, static_cast<size_t>(sz), fp) == static_cast<size_t>(sz));
    std::fclose(fp);
    return s;
}

// Send a raw HTTP request to 127.0.0.1:port and return the full response.
std::string HttpRequest(uint16_t port, const std::string& req) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    int rc = -1;
    for (int i = 0; i < 40; ++i) {
        rc = connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
        if (rc == 0) break;
        usleep(25000);
    }
    assert(rc == 0);
    size_t sent = 0;
    while (sent < req.size()) {
        ssize_t n = send(fd, req.data() + sent, req.size() - sent, 0);
        assert(n > 0);
        sent += static_cast<size_t>(n);
    }
    std::string resp;
    char buf[4096];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    return resp;
}

void TestSha256() {
    assert(Sha256::HashBufferHex("", 0) ==
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(Sha256::HashBufferHex("abc", 3) ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::printf("[PASS] TestSha256\n");
}

void TestQrCode() {
    QrCode qr;
    assert(GenerateQrCode("http://192.168.1.42:8080", qr));
    assert(qr.size >= 25);
    // Verify top-left finder pattern 7x7 outer border is dark
    for (int i = 0; i < 7; ++i) {
        assert(qr.Get(i, 0));
        assert(qr.Get(0, i));
        assert(qr.Get(i, 6));
        assert(qr.Get(6, i));
    }
    // Center 3x3 of top-left finder is dark
    assert(qr.Get(3, 3));
    // Separator is light
    assert(!qr.Get(7, 0));
    std::printf("[PASS] TestQrCode (size=%dx%d)\n", qr.size, qr.size);
}

void TestXisoExtraction() {
    const std::string dir = MakeTempDir("xiso");
    const std::string iso_path = JoinPath(dir, "test.xiso");

    // Build a valid minimal XISO image:
    // Sector 32 (0x10000): header ("MICROSOFT*XBOX*MEDIA", root_sector=33, root_size=2048)
    // Sector 33 (0x10800): root dir entry -> "default.xex" at sector 34, size 12
    // Sector 34 (0x11000): file payload "XEX2_PAYLOAD"
    std::vector<uint8_t> img(35u * 2048u, 0);
    std::memcpy(&img[32u * 2048u], "MICROSOFT*XBOX*MEDIA", 20);
    uint32_t root_sec = 33, root_sz = 2048;
    std::memcpy(&img[32u * 2048u + 20], &root_sec, 4);
    std::memcpy(&img[32u * 2048u + 24], &root_sz, 4);

    uint8_t* ent = &img[33u * 2048u];
    uint16_t left = 0, right = 0;
    uint32_t fsec = 34, fsz = 12;
    std::memcpy(ent + 0, &left, 2);
    std::memcpy(ent + 2, &right, 2);
    std::memcpy(ent + 4, &fsec, 4);
    std::memcpy(ent + 8, &fsz, 4);
    ent[12] = 0x20; // regular file
    ent[13] = 11;   // strlen("default.xex")
    std::memcpy(ent + 14, "default.xex", 11);

    std::memcpy(&img[34u * 2048u], "XEX2_PAYLOAD", 12);
    WriteFileBytes(iso_path, img.data(), img.size());

    assert(IsXisoImage(iso_path));
    const std::string out_dir = JoinPath(dir, "out");
    std::string err;
    assert(ExtractXisoArchive(iso_path, out_dir, nullptr, err));
    assert(ReadFileStr(JoinPath(out_dir, "default.xex")) == "XEX2_PAYLOAD");
    std::printf("[PASS] TestXisoExtraction\n");
}

void TestZipExtraction() {
    const std::string dir = MakeTempDir("zip");
    const std::string zip_path = JoinPath(dir, "test.zip");

    // Build a minimal valid STORE ZIP containing "Data/hello.txt" -> "HELLO_PS4"
    const std::string name = "Data/hello.txt";
    const std::string body = "HELLO_PS4";
    std::vector<uint8_t> z;
    auto push16 = [&](uint16_t v) { z.push_back(v & 0xFF); z.push_back((v >> 8) & 0xFF); };
    auto push32 = [&](uint32_t v) { push16(v & 0xFFFF); push16((v >> 16) & 0xFFFF); };

    // Local file header
    push32(0x04034b50u);
    push16(20); push16(0); push16(0); push16(0); push16(0);
    push32(0); // crc (unchecked by extractor)
    push32(static_cast<uint32_t>(body.size()));
    push32(static_cast<uint32_t>(body.size()));
    push16(static_cast<uint16_t>(name.size()));
    push16(0);
    z.insert(z.end(), name.begin(), name.end());
    z.insert(z.end(), body.begin(), body.end());

    const uint32_t cd_off = static_cast<uint32_t>(z.size());
    // Central directory header
    push32(0x02014b50u);
    push16(20); push16(20); push16(0); push16(0); push16(0); push16(0);
    push32(0);
    push32(static_cast<uint32_t>(body.size()));
    push32(static_cast<uint32_t>(body.size()));
    push16(static_cast<uint16_t>(name.size()));
    push16(0); push16(0); push16(0); push16(0); push32(0);
    push32(0); // local header offset
    z.insert(z.end(), name.begin(), name.end());

    const uint32_t cd_sz = static_cast<uint32_t>(z.size()) - cd_off;
    // EOCD
    push32(0x06054b50u);
    push16(0); push16(0); push16(1); push16(1);
    push32(cd_sz);
    push32(cd_off);
    push16(0);

    WriteFileBytes(zip_path, z.data(), z.size());

    const std::string out_dir = JoinPath(dir, "out");
    std::string err;
    assert(ExtractZipArchive(zip_path, out_dir, nullptr, err));
    assert(ReadFileStr(JoinPath(out_dir, "Data/hello.txt")) == "HELLO_PS4");
    std::printf("[PASS] TestZipExtraction\n");
}

void TestTrackerModAudio() {
    auto mod = BuildDefaultCracktroMod();
    assert(mod.size() > 1084u);
    ModPlayer player;
    assert(player.Load(mod.data(), mod.size()));
    float stereo[256 * 2]{};
    float peak = 0.0f;
    for (int blk = 0; blk < 20; ++blk) {
        player.RenderStereoFloat(stereo, 256);
        for (float s : stereo) {
            peak = std::max(peak, std::fabs(s));
        }
    }
    assert(peak > 0.01f && peak <= 0.96f);
    std::printf("[PASS] TestTrackerModAudio (peak=%.3f)\n", peak);
}

void TestMinimalFpkgAndGoldHenRpi() {
    const std::string dir = MakeTempDir("fpkg");
    WriteFileBytes(JoinPath(dir, "eboot.bin"), "FAKE_SELF_EBOOT", 15);
    WriteFileBytes(JoinPath(dir, "param.sfo"), "\0PSF_PARAM_SFO", 14);
    WriteFileBytes(JoinPath(dir, "icon0.png"), "\x89PNG_ICON", 9);

    // Start a mock GoldHEN RPI HTTP server on an ephemeral port.
    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    assert(sfd >= 0);
    int opt = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    assert(bind(sfd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0);
    socklen_t alen = sizeof(addr);
    assert(getsockname(sfd, reinterpret_cast<struct sockaddr*>(&addr), &alen) == 0);
    const uint16_t rpi_port = ntohs(addr.sin_port);
    assert(listen(sfd, 2) == 0);

    std::string received_body;
    std::thread mock_rpi([&]() {
        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd >= 0) {
            char buf[2048]{};
            ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
            if (n > 0) received_body.assign(buf, static_cast<size_t>(n));
            const char* resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 20\r\n\r\n{\"status\":\"success\"}";
            send(cfd, resp, std::strlen(resp), 0);
            close(cfd);
        }
        close(sfd);
    });

    GameManifest m;
    m.title = "Otomedius Excellent";
    m.title_id = "4B4E083A";
    m.pkg_config.eboot_path = JoinPath(dir, "eboot.bin");
    m.pkg_config.param_sfo_path = JoinPath(dir, "param.sfo");
    m.pkg_config.icon0_path = JoinPath(dir, "icon0.png");
    m.pkg_config.pkg_output_dir = JoinPath(dir, "pkg_out");
    m.pkg_config.rpi_host = "127.0.0.1";
    m.pkg_config.rpi_port = rpi_port;

    std::string pkg_path, err;
    assert(BuildMinimalGameFpkg(m, pkg_path, err));
    uint64_t pkg_sz = 0;
    assert(GetFileSize(pkg_path, pkg_sz) && pkg_sz > 0x10000u);
    assert(TriggerGoldHenRpiInstall("127.0.0.1", rpi_port, pkg_path, err));
    mock_rpi.join();

    assert(received_body.find("POST /api/install") != std::string::npos);
    assert(received_body.find("4B4E083A_game.pkg") != std::string::npos);
    assert(RemoveFileIfExists(pkg_path));
    assert(!GetFileSize(pkg_path, pkg_sz));
    std::printf("[PASS] TestMinimalFpkgAndGoldHenRpi (pkg_size=%llu)\n",
                static_cast<unsigned long long>(pkg_sz));
}

void TestEndToEndProvisioningFlow() {
    const std::string dir = MakeTempDir("e2e");
    const std::string payload = "OTOMEDIUS_XEX_BINARY_DATA_1234567890";
    const std::string expected_hash = Sha256::HashBufferHex(payload.data(), payload.size());

    GameManifest m;
    m.title = "Otomedius Excellent";
    m.title_id = "4B4E083A";
    m.data_root = dir;
    m.http_port = 18089;
    m.timeout_ms = 8000;
    m.required_files = {
        {"default.xex", payload.size(), expected_hash, false}
    };
    m.completion_mode = CompletionMode::kDirectBootAfterProvision;

    // 1. Missing initially -> verify returns false
    assert(!Provisioner_VerifyGameData(m).all_ok);

    // 2. Run Provisioner_EnsureGameData on a background thread and upload via LAN HTTP
    std::atomic<bool> prov_ok{false};
    std::thread prov_thread([&]() {
        prov_ok.store(Provisioner_EnsureGameData(m));
    });

    // Check GET / serves HTML5 UI
    const std::string html_resp = HttpRequest(m.http_port, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(html_resp.find("200 OK") != std::string::npos);
    assert(html_resp.find("OrbisRecompProvisioner") != std::string::npos);

    // Check GET /status returns JSON
    const std::string st_resp = HttpRequest(m.http_port, "GET /status HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(st_resp.find("\"titleId\":\"4B4E083A\"") != std::string::npos);

    // Upload default.xex via POST /upload with X-Filename header
    std::ostringstream up;
    up << "POST /upload HTTP/1.1\r\n"
       << "Host: localhost\r\n"
       << "X-Filename: default.xex\r\n"
       << "Content-Type: application/octet-stream\r\n"
       << "Content-Length: " << payload.size() << "\r\n\r\n"
       << payload;
    const std::string up_resp = HttpRequest(m.http_port, up.str());
    assert(up_resp.find("200 OK") != std::string::npos);

    prov_thread.join();
    assert(prov_ok.load());

    // 3. Subsequent call returns true immediately (fast path)
    assert(Provisioner_EnsureGameData(m));
    std::printf("[PASS] TestEndToEndProvisioningFlow\n");
}

} // namespace

int main() {
    TestSha256();
    TestQrCode();
    TestXisoExtraction();
    TestZipExtraction();
    TestTrackerModAudio();
    TestMinimalFpkgAndGoldHenRpi();
    TestEndToEndProvisioningFlow();
    std::printf("\nAll OrbisRecompProvisioner tests passed!\n");
    return 0;
}
