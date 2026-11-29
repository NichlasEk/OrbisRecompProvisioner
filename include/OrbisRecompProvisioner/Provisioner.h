#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace orbis_provisioner {

/// How uploaded files are placed into the game data directory.
enum class IngestFlags : uint32_t {
    kNone         = 0,
    kRawPlacement = 1u << 0, ///< Write uploaded files directly to data_root/<filename>
    kExtractXiso  = 1u << 1, ///< Auto-extract uploaded .iso/.xiso Xbox/X360 disc images
    kExtractZip   = 1u << 2, ///< Auto-extract uploaded .zip archives (STORE & DEFLATE)
    kAutoAll      = kRawPlacement | kExtractXiso | kExtractZip
};

inline IngestFlags operator|(IngestFlags a, IngestFlags b) {
    return static_cast<IngestFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
inline bool HasFlag(IngestFlags mask, IngestFlags flag) {
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(flag)) != 0;
}

/// Action taken once all required game data files are verified on disk.
enum class CompletionMode : uint32_t {
    /// The running .pkg is already the game's final package; return true immediately to boot.
    kDirectBootAfterProvision = 0,
    /// Pack a minimal fPKG (eboot.bin, param.sfo, icon0.png, pic1.png - excluding game data)
    /// into /data/pkg/<TitleID>_game.pkg, trigger GoldHEN Remote Package Installer on
    /// 127.0.0.1:12800/api/install, and delete the temporary .pkg after confirmation.
    kBuildAndInstallMinimalFpkg = 1
};

/// Describes a single required (or optional) file expected in /data/recomp/<TitleID>/.
struct ManifestFile {
    std::string relative_path;   ///< Relative path under data_root (e.g. "default.xex" or "Data/game.bin")
    uint64_t    expected_size = 0; ///< Expected byte size (0 = accept any non-zero size)
    std::string expected_sha256; ///< Lowercase 64-char hex SHA-256 (empty = skip hash check)
    bool        optional = false;
};

/// Configuration for optional minimal fPKG generation + GoldHEN RPI installation.
struct MinimalPkgConfig {
    std::string content_id;       ///< 36-char PS4 Content ID (e.g. "UP9000-CUSA9083A_00-OTOMEDIUS0000000")
    std::string eboot_path;       ///< Source eboot.bin (default: "/app0/eboot.bin")
    std::string param_sfo_path;   ///< Source param.sfo (default: "/app0/sce_sys/param.sfo")
    std::string icon0_path;       ///< Source icon0.png (default: "/app0/sce_sys/icon0.png")
    std::string pic1_path;        ///< Source pic1.png  (default: "/app0/sce_sys/pic1.png")
    std::string pkg_output_dir;   ///< Temp output dir  (default: "/data/pkg")
    std::string rpi_host = "127.0.0.1";
    uint16_t    rpi_port = 12800;
};

/// Complete game provisioning manifest passed to Provisioner_EnsureGameData().
struct GameManifest {
    std::string title;            ///< Human-readable game title (e.g. "Otomedius Excellent")
    std::string title_id;         ///< Unique TitleID folder name (e.g. "4B4E083A")
    std::string data_root;        ///< Optional override; empty => "/data/recomp/<title_id>"
    std::string instructions_sv;  ///< Swedish setup instructions shown in web UI
    std::string instructions_en;  ///< English setup instructions shown in web UI

    std::vector<ManifestFile> required_files;

    IngestFlags    ingest_flags    = IngestFlags::kAutoAll;
    CompletionMode completion_mode = CompletionMode::kDirectBootAfterProvision;
    MinimalPkgConfig pkg_config;

    uint16_t http_port = 8080;    ///< LAN HTTP server port (default 8080, plain HTTP)

    /// Optional custom ProTracker .mod binary (in-memory) or file path (e.g. "/app0/assets/cracktro.mod")
    /// for PS4 cracktro background music. Leave empty/null to use the built-in 4-pattern chiptune .mod.
    const uint8_t* tracker_mod_data = nullptr;
    size_t         tracker_mod_size = 0;
    std::string    tracker_mod_path;

    /// Optional testing timeout in milliseconds (0 = run until provisioning succeeds).
    uint32_t timeout_ms = 0;
    // Optional single-file installer. Accept only the first manifest file as a raw body.
    bool single_file_upload = false;
    std::string installer_html;
    std::string presenter;
    std::string display_hint;
};

/// Verification result for a single manifest file.
struct FileVerifyStatus {
    std::string relative_path;
    bool        present = false;
    bool        size_ok = false;
    bool        hash_ok = false;
    uint64_t    actual_size = 0;
    std::string actual_sha256;
};

/// Aggregate verification result across all manifest files.
struct VerificationReport {
    bool                          all_ok = false;
    size_t                        verified_count = 0;
    size_t                        required_count = 0;
    std::vector<FileVerifyStatus> files;
};

/// Resolve the effective game data root directory for a manifest.
std::string Provisioner_ResolveDataRoot(const GameManifest& manifest);

/// Verify all manifest files currently on disk without starting the UI/server.
VerificationReport Provisioner_VerifyGameData(const GameManifest& manifest);

/// Main entry point called at startup of any statically recompiled PS4 port.
///
/// 1. Checks /data/recomp/<TitleID>/ against manifest sizes & SHA-256 digests.
/// 2. If all required files are valid: returns true immediately (zero delay).
/// 3. Otherwise: launches the LAN HTTP server, 60 FPS cracktro UI + QR code,
///    and sceAudioOut tracker music until all game data is uploaded & verified
///    (and optionally packed + installed via GoldHEN RPI).
///
/// Returns true when game data is ready and the game may boot normally.
bool Provisioner_EnsureGameData(const GameManifest& manifest);

} // namespace orbis_provisioner
