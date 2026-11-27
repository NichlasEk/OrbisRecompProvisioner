#include "fpkg_builder.h"
#include "fs_utils.h"
#include "sha256.h"

#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

namespace orbis_provisioner {

namespace {

inline void WriteU32BE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

inline void WriteU64BE(uint8_t* p, uint64_t v) {
    WriteU32BE(p, static_cast<uint32_t>(v >> 32));
    WriteU32BE(p + 4, static_cast<uint32_t>(v & 0xFFFFFFFFu));
}

inline void WriteU32LE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void WriteU64LE(uint8_t* p, uint64_t v) {
    WriteU32LE(p, static_cast<uint32_t>(v & 0xFFFFFFFFu));
    WriteU32LE(p + 4, static_cast<uint32_t>(v >> 32));
}

inline uint64_t AlignUp(uint64_t v, uint64_t align) {
    return (v + align - 1u) & ~(align - 1u);
}

bool ReadWholeFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    if (fseeko(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    const off_t sz = ftello(fp);
    if (sz < 0 || fseeko(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    const bool ok = (sz == 0) || (std::fread(out.data(), 1, out.size(), fp) == out.size());
    std::fclose(fp);
    return ok;
}

/// Build a minimal valid PS4 PFS image (64 KB blocks) holding eboot.bin in the root directory.
std::vector<uint8_t> BuildMinimalPfsImage(const std::vector<uint8_t>& eboot_data) {
    constexpr uint64_t kBlockSize = 0x10000u; // 64 KB PFS block
    // Block 0: PFS superblock
    // Block 1: Inode table (superroot + root dir + eboot.bin)
    // Block 2: Root directory entry table ("eboot.bin")
    // Block 3..N: eboot.bin file payload
    const uint64_t eboot_blocks = std::max<uint64_t>(1u, (eboot_data.size() + kBlockSize - 1u) / kBlockSize);
    const uint64_t total_blocks = 3u + eboot_blocks;
    std::vector<uint8_t> pfs(static_cast<size_t>(total_blocks * kBlockSize), 0);

    // Block 0: PFS Superblock (PFS version 1, magic 0x20130315)
    uint8_t* sb = pfs.data();
    WriteU64LE(sb + 0x00, 1u);             // version
    WriteU64LE(sb + 0x08, 0x20130315ull);  // magic
    WriteU64LE(sb + 0x10, 0u);             // id
    sb[0x18] = 0x02;                       // fmode (read-only)
    sb[0x19] = 0x00;                       // clean
    sb[0x1A] = 0x01;                       // ronly
    WriteU32LE(sb + 0x20, static_cast<uint32_t>(kBlockSize)); // blocksize
    WriteU32LE(sb + 0x24, 1u);             // nbackup
    WriteU64LE(sb + 0x28, total_blocks);   // nblock
    WriteU64LE(sb + 0x30, 1u);             // dinode_block_count
    WriteU64LE(sb + 0x38, 3u);             // ndinode (0=superroot, 1=root, 2=eboot.bin)
    WriteU64LE(sb + 0x40, 1u);             // superroot_ino

    // Block 1: Dinode table (168 bytes per dinode)
    // Inode 1 (root dir) -> block 2
    uint8_t* ino1 = pfs.data() + kBlockSize + 1 * 168u;
    WriteU32LE(ino1 + 0x00, 0x41EDu);      // mode = S_IFDIR | 0755
    WriteU32LE(ino1 + 0x04, 2u);           // nlink
    WriteU64LE(ino1 + 0x08, 64u);          // size
    WriteU32LE(ino1 + 0x58, 2u);           // direct block[0] = 2

    // Inode 2 (eboot.bin) -> blocks 3..
    uint8_t* ino2 = pfs.data() + kBlockSize + 2 * 168u;
    WriteU32LE(ino2 + 0x00, 0x81EDu);      // mode = S_IFREG | 0755
    WriteU32LE(ino2 + 0x04, 1u);           // nlink
    WriteU64LE(ino2 + 0x08, eboot_data.size());
    WriteU32LE(ino2 + 0x58, 3u);           // direct block[0] = 3

    // Block 2: Root directory entry for "eboot.bin"
    uint8_t* dirent = pfs.data() + 2 * kBlockSize;
    WriteU32LE(dirent + 0x00, 2u);         // inode = 2
    WriteU32LE(dirent + 0x04, 2u);         // type = regular file
    WriteU32LE(dirent + 0x08, 9u);         // namelen = strlen("eboot.bin")
    WriteU32LE(dirent + 0x0C, 32u);        // entsize
    std::memcpy(dirent + 0x10, "eboot.bin", 9);

    // Block 3+: eboot.bin payload
    if (!eboot_data.empty()) {
        std::memcpy(pfs.data() + 3 * kBlockSize, eboot_data.data(), eboot_data.size());
    }
    return pfs;
}

struct PkgMetaEntry {
    uint32_t             id;
    std::vector<uint8_t> data;
};

} // namespace

bool BuildMinimalGameFpkg(const GameManifest& manifest,
                          std::string& out_pkg_path,
                          std::string& out_error) {
    const std::string pkg_dir = manifest.pkg_config.pkg_output_dir.empty()
        ? "/data/pkg"
        : manifest.pkg_config.pkg_output_dir;
    if (!EnsureDirectoryExists(pkg_dir)) {
        out_error = "Failed to create output directory: " + pkg_dir;
        return false;
    }

    const std::string eboot_path = manifest.pkg_config.eboot_path.empty()
        ? "/app0/eboot.bin" : manifest.pkg_config.eboot_path;
    const std::string sfo_path = manifest.pkg_config.param_sfo_path.empty()
        ? "/app0/sce_sys/param.sfo" : manifest.pkg_config.param_sfo_path;
    const std::string icon_path = manifest.pkg_config.icon0_path.empty()
        ? "/app0/sce_sys/icon0.png" : manifest.pkg_config.icon0_path;
    const std::string pic1_path = manifest.pkg_config.pic1_path.empty()
        ? "/app0/sce_sys/pic1.png" : manifest.pkg_config.pic1_path;

    std::vector<uint8_t> eboot_data;
    if (!ReadWholeFile(eboot_path, eboot_data) || eboot_data.empty()) {
        out_error = "Missing eboot.bin for minimal fPKG: " + eboot_path;
        return false;
    }

    std::vector<PkgMetaEntry> entries;
    std::vector<uint8_t> tmp;
    if (ReadWholeFile(sfo_path, tmp) && !tmp.empty()) {
        entries.push_back(PkgMetaEntry{0x00001000u, std::move(tmp)}); // param.sfo
    } else {
        out_error = "Missing param.sfo for minimal fPKG: " + sfo_path;
        return false;
    }
    if (ReadWholeFile(icon_path, tmp) && !tmp.empty()) {
        entries.push_back(PkgMetaEntry{0x00001200u, std::move(tmp)}); // icon0.png
    }
    if (ReadWholeFile(pic1_path, tmp) && !tmp.empty()) {
        entries.push_back(PkgMetaEntry{0x00001220u, std::move(tmp)}); // pic1.png
    }

    // Build entry digest table (entry ID 0x00000001)
    std::vector<uint8_t> digest_table(entries.size() * 32u, 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        Sha256 sha;
        sha.Update(entries[i].data.data(), entries[i].data.size());
        sha.Final(digest_table.data() + i * 32u);
    }
    entries.insert(entries.begin(), PkgMetaEntry{0x00000001u, std::move(digest_table)});

    // Build minimal PFS image containing only eboot.bin
    std::vector<uint8_t> pfs_image = BuildMinimalPfsImage(eboot_data);
    uint8_t pfs_digest[32]{};
    {
        Sha256 sha;
        sha.Update(pfs_image.data(), pfs_image.size());
        sha.Final(pfs_digest);
    }

    // Layout:
    //   0x0000 .. 0x1000 : PS4 PKG header (4096 bytes)
    //   0x2000 ..        : Entry table (32 bytes per entry)
    //   Aligned 0x4000   : Metadata entry blobs (param.sfo, icon0.png, pic1.png, digests)
    //   Aligned 0x10000  : PFS image (eboot.bin)
    constexpr uint64_t kEntryTableOffset = 0x2000u;
    const uint64_t entry_table_bytes = entries.size() * 32u;
    uint64_t cursor = AlignUp(kEntryTableOffset + entry_table_bytes, 0x1000u);

    std::vector<uint64_t> entry_offsets(entries.size(), 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        entry_offsets[i] = cursor;
        cursor = AlignUp(cursor + entries[i].data.size(), 0x100u);
    }

    const uint64_t pfs_offset = AlignUp(cursor, 0x10000u);
    const uint64_t pkg_total_size = pfs_offset + pfs_image.size();

    // Build 4096-byte CNTG header
    std::vector<uint8_t> header(0x1000u, 0);
    WriteU32BE(header.data() + 0x000, 0x7F434E54u); // "\x7FCNT"
    WriteU32BE(header.data() + 0x004, 0x00000001u); // pkg_type = PS4
    WriteU32BE(header.data() + 0x00C, 0x00000001u); // file_count
    WriteU32BE(header.data() + 0x010, static_cast<uint32_t>(entries.size()));
    WriteU32BE(header.data() + 0x018, static_cast<uint32_t>(kEntryTableOffset));
    WriteU32BE(header.data() + 0x01C, static_cast<uint32_t>(pfs_offset - kEntryTableOffset));
    WriteU64BE(header.data() + 0x020, kEntryTableOffset); // body_offset
    WriteU64BE(header.data() + 0x028, pkg_total_size - kEntryTableOffset); // body_size

    std::string cid = manifest.pkg_config.content_id;
    if (cid.empty()) {
        cid = "IV0000-CUSA00000_00-" + manifest.title_id + "00000000";
    }
    if (cid.size() > 36u) cid.resize(36u);
    std::memcpy(header.data() + 0x040, cid.data(), cid.size());

    WriteU32BE(header.data() + 0x074, 0x00000001u); // content_type = GD (Game Data)
    WriteU32BE(header.data() + 0x078, 0x80000000u); // fake-signed fPKG flag
    WriteU64BE(header.data() + 0x410, pfs_offset);
    WriteU64BE(header.data() + 0x418, pfs_image.size());
    std::memcpy(header.data() + 0x440, pfs_digest, 32u);

    // Fake-sign header digest at 0xFE0
    {
        Sha256 sha;
        sha.Update(header.data(), 0xFE0u);
        sha.Final(header.data() + 0xFE0u);
    }

    out_pkg_path = JoinPath(pkg_dir, manifest.title_id + "_game.pkg");
    FILE* fp = std::fopen(out_pkg_path.c_str(), "wb");
    if (!fp) {
        out_error = "Unable to create minimal fPKG file: " + out_pkg_path;
        return false;
    }

    auto write_at = [&](uint64_t off, const void* data, size_t len) -> bool {
        if (fseeko(fp, static_cast<off_t>(off), SEEK_SET) != 0) return false;
        return len == 0 || std::fwrite(data, 1, len, fp) == len;
    };

    bool ok = write_at(0, header.data(), header.size());

    // Write entry table
    std::vector<uint8_t> table(entry_table_bytes, 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        uint8_t* e = table.data() + i * 32u;
        WriteU32BE(e + 0x00, entries[i].id);
        WriteU32BE(e + 0x04, 0u); // filename_offset
        WriteU32BE(e + 0x08, 0u); // flags1 (unencrypted fake-PKG)
        WriteU32BE(e + 0x0C, 0u); // flags2
        WriteU32BE(e + 0x10, static_cast<uint32_t>(entry_offsets[i]));
        WriteU32BE(e + 0x14, static_cast<uint32_t>(entries[i].data.size()));
    }
    ok = ok && write_at(kEntryTableOffset, table.data(), table.size());

    for (size_t i = 0; i < entries.size() && ok; ++i) {
        ok = write_at(entry_offsets[i], entries[i].data.data(), entries[i].data.size());
    }
    ok = ok && write_at(pfs_offset, pfs_image.data(), pfs_image.size());

    std::fclose(fp);
    if (!ok) {
        RemoveFileIfExists(out_pkg_path);
        out_error = "I/O error writing minimal fPKG";
        return false;
    }
    return true;
}

bool TriggerGoldHenRpiInstall(const std::string& rpi_host,
                              uint16_t rpi_port,
                              const std::string& pkg_path,
                              std::string& out_error) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        out_error = "Failed to create socket for GoldHEN RPI";
        return false;
    }

    struct timeval tv{};
    tv.tv_sec = 10;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(rpi_port);
    if (inet_pton(AF_INET, rpi_host.c_str(), &addr.sin_addr) != 1) {
        close(fd);
        out_error = "Invalid GoldHEN RPI IP address: " + rpi_host;
        return false;
    }

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        close(fd);
        out_error = "Could not connect to GoldHEN RPI at " + rpi_host + ":" + std::to_string(rpi_port);
        return false;
    }

    const std::string payload = "{\"type\":\"direct\",\"packages\":[\"" + pkg_path + "\"]}";
    const std::string req_str =
        "POST /api/install HTTP/1.1\r\n"
        "Host: " + rpi_host + ":" + std::to_string(rpi_port) + "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + std::to_string(payload.size()) + "\r\n"
        "Connection: close\r\n\r\n" +
        payload;

    size_t sent = 0;
    while (sent < req_str.size()) {
        const ssize_t n = send(fd, req_str.data() + sent, req_str.size() - sent, 0);
        if (n <= 0) {
            close(fd);
            out_error = "Failed sending request to GoldHEN RPI";
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    std::string resp;
    char buf[1024];
    for (;;) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
        if (resp.size() > 65536u) break;
    }
    close(fd);

    // Expect HTTP 200 and no explicit failure status.
    const bool http_ok = (resp.find("HTTP/1.1 200") != std::string::npos ||
                          resp.find("HTTP/1.0 200") != std::string::npos);
    const bool rpi_fail = (resp.find("\"status\":\"fail\"") != std::string::npos ||
                           resp.find("\"status\": \"fail\"") != std::string::npos);
    if (!http_ok || rpi_fail) {
        out_error = "GoldHEN RPI rejected install request: " + resp.substr(0, 160);
        return false;
    }
    return true;
}

} // namespace orbis_provisioner
