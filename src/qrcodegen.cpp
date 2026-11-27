#include "qrcodegen.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace orbis_provisioner {

namespace {

// Version 1..6 parameters for ECC Level L (single block for V1..V5, 2 blocks for V6).
struct QrVersionSpec {
    int version;
    int size;
    int total_codewords;
    int ecc_codewords_per_block;
    int num_blocks;
    int data_codewords_per_block;
    int align_pos; // 0 if none (V1)
};

constexpr QrVersionSpec kSpecs[6] = {
    {1, 21,  26,  7, 1, 19,  0},
    {2, 25,  44, 10, 1, 34, 18},
    {3, 29,  70, 15, 1, 55, 22},
    {4, 33, 100, 20, 1, 80, 26},
    {5, 37, 134, 26, 1, 108, 30},
    {6, 41, 172, 18, 2, 68, 34},
};

uint8_t GfMul(uint8_t x, uint8_t y) {
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return static_cast<uint8_t>(z);
}

std::vector<uint8_t> RsDivisor(int degree) {
    std::vector<uint8_t> result(static_cast<size_t>(degree), 0);
    result[static_cast<size_t>(degree - 1)] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            result[static_cast<size_t>(j)] = GfMul(result[static_cast<size_t>(j)], root);
            if (j + 1 < degree) {
                result[static_cast<size_t>(j)] ^= result[static_cast<size_t>(j + 1)];
            }
        }
        root = GfMul(root, 0x02);
    }
    return result;
}

std::vector<uint8_t> RsRemainder(const uint8_t* data, size_t len, const std::vector<uint8_t>& divisor) {
    std::vector<uint8_t> result(divisor.size(), 0);
    for (size_t i = 0; i < len; ++i) {
        const uint8_t factor = data[i] ^ result[0];
        result.erase(result.begin());
        result.push_back(0);
        for (size_t j = 0; j < divisor.size(); ++j) {
            result[j] ^= GfMul(divisor[j], factor);
        }
    }
    return result;
}

void AppendBits(std::vector<uint8_t>& bits, uint32_t val, int count) {
    for (int i = count - 1; i >= 0; --i) {
        bits.push_back(static_cast<uint8_t>((val >> i) & 1u));
    }
}

void SetFuncModule(std::vector<uint8_t>& modules, std::vector<uint8_t>& is_func,
                   int size, int x, int y, bool dark) {
    if (x < 0 || y < 0 || x >= size || y >= size) return;
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x);
    modules[idx] = dark ? 1u : 0u;
    is_func[idx] = 1u;
}

void DrawFinderPattern(std::vector<uint8_t>& modules, std::vector<uint8_t>& is_func,
                       int size, int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const int dist = std::max(std::abs(dx), std::abs(dy));
            const int xx = cx + dx;
            const int yy = cy + dy;
            if (xx >= 0 && xx < size && yy >= 0 && yy < size) {
                const bool dark = (dist != 2 && dist != 4);
                SetFuncModule(modules, is_func, size, xx, yy, dark);
            }
        }
    }
}

void DrawAlignmentPattern(std::vector<uint8_t>& modules, std::vector<uint8_t>& is_func,
                          int size, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            const int dist = std::max(std::abs(dx), std::abs(dy));
            SetFuncModule(modules, is_func, size, cx + dx, cy + dy, dist != 1);
        }
    }
}

void DrawFormatBits(std::vector<uint8_t>& modules, std::vector<uint8_t>& is_func,
                    int size, int mask) {
    // ECC Level L => format bits prefix = 01 (value 1)
    const int data = (1 << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    const int bits = ((data << 10) | rem) ^ 0x5412;

    // First copy (top-left)
    for (int i = 0; i <= 5; ++i)
        SetFuncModule(modules, is_func, size, 8, i, ((bits >> i) & 1) != 0);
    SetFuncModule(modules, is_func, size, 8, 7, ((bits >> 6) & 1) != 0);
    SetFuncModule(modules, is_func, size, 8, 8, ((bits >> 7) & 1) != 0);
    SetFuncModule(modules, is_func, size, 7, 8, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; ++i)
        SetFuncModule(modules, is_func, size, 14 - i, 8, ((bits >> i) & 1) != 0);

    // Second copy (top-right and bottom-left)
    for (int i = 0; i < 8; ++i)
        SetFuncModule(modules, is_func, size, size - 1 - i, 8, ((bits >> i) & 1) != 0);
    for (int i = 8; i < 15; ++i)
        SetFuncModule(modules, is_func, size, 8, size - 15 + i, ((bits >> i) & 1) != 0);
    SetFuncModule(modules, is_func, size, 8, size - 8, true); // Dark module
}

bool MaskBit(int mask, int x, int y) {
    switch (mask) {
        case 0: return ((x + y) % 2) == 0;
        case 1: return (y % 2) == 0;
        case 2: return (x % 3) == 0;
        case 3: return ((x + y) % 3) == 0;
        case 4: return (((y / 2) + (x / 3)) % 2) == 0;
        case 5: return ((x * y) % 2 + (x * y) % 3) == 0;
        case 6: return (((x * y) % 2 + (x * y) % 3) % 2) == 0;
        case 7: return (((x + y) % 2 + (x * y) % 3) % 2) == 0;
        default: return false;
    }
}

int PenaltyScore(const std::vector<uint8_t>& m, int size) {
    int penalty = 0;
    // Rule 1: adjacent modules in row/col in same color
    for (int y = 0; y < size; ++y) {
        int run_len = 1;
        uint8_t run_col = m[static_cast<size_t>(y) * size];
        for (int x = 1; x < size; ++x) {
            const uint8_t c = m[static_cast<size_t>(y) * size + x];
            if (c == run_col) {
                ++run_len;
                if (run_len == 5) penalty += 3;
                else if (run_len > 5) penalty += 1;
            } else {
                run_col = c;
                run_len = 1;
            }
        }
    }
    for (int x = 0; x < size; ++x) {
        int run_len = 1;
        uint8_t run_col = m[static_cast<size_t>(x)];
        for (int y = 1; y < size; ++y) {
            const uint8_t c = m[static_cast<size_t>(y) * size + x];
            if (c == run_col) {
                ++run_len;
                if (run_len == 5) penalty += 3;
                else if (run_len > 5) penalty += 1;
            } else {
                run_col = c;
                run_len = 1;
            }
        }
    }
    // Rule 2: 2x2 blocks of same color
    for (int y = 0; y < size - 1; ++y) {
        for (int x = 0; x < size - 1; ++x) {
            const uint8_t c = m[static_cast<size_t>(y) * size + x];
            if (c == m[static_cast<size_t>(y) * size + x + 1] &&
                c == m[static_cast<size_t>(y + 1) * size + x] &&
                c == m[static_cast<size_t>(y + 1) * size + x + 1]) {
                penalty += 3;
            }
        }
    }
    // Rule 4: balance of dark modules
    int dark = 0;
    for (uint8_t v : m) dark += (v != 0) ? 1 : 0;
    const int total = size * size;
    const int k = (std::abs(dark * 20 - total * 10) + total - 1) / total - 1;
    if (k > 0) penalty += k * 10;
    return penalty;
}

} // namespace

bool GenerateQrCode(const std::string& text, QrCode& out_qr) {
    // Byte mode overhead: 4-bit mode + 8-bit length (for V1..V9) = 12 bits -> 2 bytes overhead.
    const size_t len = text.size();
    const QrVersionSpec* spec = nullptr;
    for (const auto& s : kSpecs) {
        const int total_data_bytes = s.num_blocks * s.data_codewords_per_block;
        // 4 (mode) + 8 (len) + 8*len <= total_data_bytes * 8
        if (12 + len * 8 <= static_cast<size_t>(total_data_bytes) * 8) {
            spec = &s;
            break;
        }
    }
    if (!spec) {
        return false;
    }

    const int total_data_bytes = spec->num_blocks * spec->data_codewords_per_block;
    const int total_data_bits = total_data_bytes * 8;

    std::vector<uint8_t> bits;
    bits.reserve(static_cast<size_t>(total_data_bits));
    AppendBits(bits, 0x4u, 4); // Byte mode
    AppendBits(bits, static_cast<uint32_t>(len), 8);
    for (unsigned char ch : text) {
        AppendBits(bits, ch, 8);
    }

    // Terminator (up to 4 zero bits)
    const int term = std::min(4, total_data_bits - static_cast<int>(bits.size()));
    AppendBits(bits, 0, term);
    while ((bits.size() % 8) != 0) {
        bits.push_back(0);
    }

    // Convert bits to data codewords and pad with 0xEC / 0x11
    std::vector<uint8_t> data_cw;
    data_cw.reserve(static_cast<size_t>(total_data_bytes));
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t byte = 0;
        for (int b = 0; b < 8; ++b) {
            byte = static_cast<uint8_t>((byte << 1) | bits[i + static_cast<size_t>(b)]);
        }
        data_cw.push_back(byte);
    }
    for (uint8_t pad = 0xECu; static_cast<int>(data_cw.size()) < total_data_bytes;
         pad = (pad == 0xECu ? 0x11u : 0xECu)) {
        data_cw.push_back(pad);
    }

    // Compute Reed-Solomon ECC per block and interleave
    const auto divisor = RsDivisor(spec->ecc_codewords_per_block);
    std::vector<std::vector<uint8_t>> data_blocks(static_cast<size_t>(spec->num_blocks));
    std::vector<std::vector<uint8_t>> ecc_blocks(static_cast<size_t>(spec->num_blocks));
    for (int b = 0; b < spec->num_blocks; ++b) {
        const size_t off = static_cast<size_t>(b) * static_cast<size_t>(spec->data_codewords_per_block);
        data_blocks[static_cast<size_t>(b)].assign(
            data_cw.begin() + static_cast<ptrdiff_t>(off),
            data_cw.begin() + static_cast<ptrdiff_t>(off + static_cast<size_t>(spec->data_codewords_per_block)));
        ecc_blocks[static_cast<size_t>(b)] =
            RsRemainder(data_blocks[static_cast<size_t>(b)].data(),
                        data_blocks[static_cast<size_t>(b)].size(), divisor);
    }

    std::vector<uint8_t> all_cw;
    all_cw.reserve(static_cast<size_t>(spec->total_codewords));
    for (int i = 0; i < spec->data_codewords_per_block; ++i) {
        for (int b = 0; b < spec->num_blocks; ++b) {
            all_cw.push_back(data_blocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
        }
    }
    for (int i = 0; i < spec->ecc_codewords_per_block; ++i) {
        for (int b = 0; b < spec->num_blocks; ++b) {
            all_cw.push_back(ecc_blocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
        }
    }

    // Build function patterns
    const int size = spec->size;
    std::vector<uint8_t> base(static_cast<size_t>(size * size), 0);
    std::vector<uint8_t> is_func(static_cast<size_t>(size * size), 0);

    // Timing patterns
    for (int i = 0; i < size; ++i) {
        SetFuncModule(base, is_func, size, 6, i, (i % 2) == 0);
        SetFuncModule(base, is_func, size, i, 6, (i % 2) == 0);
    }
    // Finder patterns
    DrawFinderPattern(base, is_func, size, 3, 3);
    DrawFinderPattern(base, is_func, size, size - 4, 3);
    DrawFinderPattern(base, is_func, size, 3, size - 4);

    // Alignment pattern (V2..V6 have one at (align_pos, align_pos))
    if (spec->align_pos > 0) {
        DrawAlignmentPattern(base, is_func, size, spec->align_pos, spec->align_pos);
    }

    // Reserve format bits area
    DrawFormatBits(base, is_func, size, 0);

    // Place codewords in zigzag scan
    size_t bit_idx = 0;
    const size_t total_bits = all_cw.size() * 8u;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; ++vert) {
            for (int j = 0; j < 2; ++j) {
                const int x = right - j;
                const bool upward = (((right + 1) & 2) == 0);
                const int y = upward ? (size - 1 - vert) : vert;
                const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x);
                if (!is_func[idx]) {
                    bool dark = false;
                    if (bit_idx < total_bits) {
                        dark = ((all_cw[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1u) != 0;
                        ++bit_idx;
                    }
                    base[idx] = dark ? 1u : 0u;
                }
            }
        }
    }

    // Evaluate all 8 masks and pick the lowest penalty
    int best_mask = 0;
    int best_penalty = 1e9;
    std::vector<uint8_t> best_modules;
    for (int mask = 0; mask < 8; ++mask) {
        std::vector<uint8_t> candidate = base;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x);
                if (!is_func[idx] && MaskBit(mask, x, y)) {
                    candidate[idx] ^= 1u;
                }
            }
        }
        DrawFormatBits(candidate, is_func, size, mask);
        const int pen = PenaltyScore(candidate, size);
        if (pen < best_penalty) {
            best_penalty = pen;
            best_mask = mask;
            best_modules = std::move(candidate);
        }
    }
    (void)best_mask;

    out_qr.size = size;
    out_qr.modules = std::move(best_modules);
    return true;
}

} // namespace orbis_provisioner
