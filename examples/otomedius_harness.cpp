#include "OrbisRecompProvisioner/Provisioner.h"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    using namespace orbis_provisioner;

    GameManifest manifest;
    manifest.title    = "Otomedius Excellent";
    manifest.title_id = "4B4E083A";
    manifest.instructions_sv =
        "Ladda upp din lagliga Xbox 360-kopia av Otomedius Excellent (4B4E083A).\n"
        "Du kan släppa en .iso/.xiso-fil direkt (packas upp automatiskt), en .zip, eller mappen med default.xex + data.bin.";
    manifest.instructions_en =
        "Upload your legal Xbox 360 backup of Otomedius Excellent (4B4E083A).\n"
        "Drop an .iso/.xiso image (auto-extracted), a .zip archive, or the folder containing default.xex + data.bin.";
    manifest.required_files = {
        {"default.xex", 0, "", false},
        {"Data/stage01.bin", 0, "", false},
    };
    manifest.ingest_flags    = IngestFlags::kAutoAll;
    manifest.completion_mode = CompletionMode::kDirectBootAfterProvision;
    manifest.http_port       = 8080;

#ifndef __ORBIS__
    // On host Linux, allow overriding data_root via argv[1] for quick local testing.
    if (argc > 1 && argv[1] && argv[1][0] != '\0') {
        manifest.data_root = argv[1];
    } else {
        manifest.data_root = "/tmp/orbis_recomp_4B4E083A";
    }
    if (argc > 2) {
        manifest.http_port = static_cast<uint16_t>(std::atoi(argv[2]));
    }
#else
    (void)argc;
    (void)argv;
#endif

    std::printf("[OtomediusHarness] Checking game data in %s...\n",
                Provisioner_ResolveDataRoot(manifest).c_str());

    if (!Provisioner_EnsureGameData(manifest)) {
        std::fprintf(stderr, "[OtomediusHarness] Provisioning aborted or failed.\n");
        return 1;
    }

    std::printf("[OtomediusHarness] All game data verified! Booting Otomedius Excellent (4B4E083A)...\n");
    return 0;
}
