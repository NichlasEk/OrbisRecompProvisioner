#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace orbis_provisioner {

class Sha256 {
public:
    Sha256();
    void Reset();
    void Update(const void* data, size_t len);
    void Final(uint8_t digest[32]);
    std::string FinalHex();

    static std::string HexEncode(const uint8_t digest[32]);
    static std::string HashBufferHex(const void* data, size_t len);
    static bool HashFileHex(const std::string& path, std::string& out_hex, uint64_t* out_size = nullptr);

private:
    void Transform(const uint8_t block[64]);

    uint32_t state_[8];
    uint64_t bit_count_;
    uint8_t  buffer_[64];
    size_t   buffer_len_;
};

} // namespace orbis_provisioner
