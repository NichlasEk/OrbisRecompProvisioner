#pragma once
#include <cstdio>
#include <cstdint>
#include <functional>
#include <string>

namespace worms {
constexpr uint64_t disc_size = 552863472;
constexpr char disc_hash[] = "29790c3926c8583eb38af993f60e2fe5db644250d4b9c244c903bbcb1d752132";
struct Recipe {
    uint64_t size, pfs;
    uint8_t digest[32], key[32];
    bool read(FILE* file);
    bool matches(const std::string& filename) const;
    bool assemble(FILE* instructions, FILE* disc, const std::string& path,
                  const std::function<void(double)>& progress) const;
};
}
