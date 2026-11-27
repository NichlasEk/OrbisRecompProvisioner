#pragma once

#include <cstdint>
#include <string>

#include "OrbisRecompProvisioner/Provisioner.h"

namespace orbis_provisioner {

/// Pack a minimal PS4 fake-PKG containing only eboot.bin, param.sfo, icon0.png, pic1.png
/// (excluding the large game data that remains in /data/recomp/<TitleID>/).
/// Writes to <pkg_output_dir>/<TitleID>_game.pkg (default /data/pkg/<TitleID>_game.pkg).
bool BuildMinimalGameFpkg(const GameManifest& manifest,
                          std::string& out_pkg_path,
                          std::string& out_error);

/// Trigger automatic installation via GoldHEN's local Remote Package Installer endpoint:
///   POST http://<rpi_host>:<rpi_port>/api/install
///   {"type":"direct","packages":["/data/pkg/<TitleID>_game.pkg"]}
bool TriggerGoldHenRpiInstall(const std::string& rpi_host,
                              uint16_t rpi_port,
                              const std::string& pkg_path,
                              std::string& out_error);

} // namespace orbis_provisioner
