#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace orbis_provisioner {

/// Compact ISO/IEC 18004 QR Code generator (Byte mode, ECC Level L, Versions 1..6, up to 134 bytes).
/// Perfect for local LAN URLs like "http://192.168.1.42:8080".
struct QrCode {
    int                  size = 0;    ///< Module width & height (e.g. 21, 25, 29, 33, 37, 41)
    std::vector<uint8_t> modules;     ///< Row-major (size * size): 1 = dark, 0 = light

    bool Get(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return modules[static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)] != 0;
    }
};

/// Encode a UTF-8/ASCII string into a scannable QR code (ECC Level L).
/// Returns false if the input exceeds 134 bytes.
bool GenerateQrCode(const std::string& text, QrCode& out_qr);

} // namespace orbis_provisioner
