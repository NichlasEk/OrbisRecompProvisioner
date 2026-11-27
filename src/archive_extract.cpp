#include "archive_extract.h"
#include "fs_utils.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

namespace orbis_provisioner {

namespace {

constexpr uint64_t kXisoSectorSize = 2048u;
constexpr uint64_t kXisoMagicOffset = 32u * kXisoSectorSize; // 0x10000
constexpr char     kXisoMagic[20] = {
    'M','I','C','R','O','S','O','F','T','*','X','B','O','X','*','M','E','D','I','A'
};
constexpr uint64_t kXisoCandidateBases[] = {
    0x00000000ull, // Raw XISO
    0x0FD90000ull, // Xbox 360 XGD2 game partition
    0x02080000ull, // Xbox 360 XGD3 game partition
    0x18300000ull  // Original Xbox redump partition
};

inline uint16_t ReadU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool Seek64(FILE* fp, uint64_t offset) {
    return fseeko(fp, static_cast<off_t>(offset), SEEK_SET) == 0;
}

struct XisoExtractContext {
    FILE*                   fp = nullptr;
    uint64_t                base_offset = 0;
    std::string             output_dir;
    ExtractProgressCallback on_progress;
    uint64_t                bytes_extracted = 0;
    uint64_t                total_bytes = 0;
    std::vector<uint8_t>    chunk_buf;
    std::string             error;
};

struct XisoFileEntry {
    std::string rel_path;
    uint64_t    sector = 0;
    uint64_t    size = 0;
};

bool CollectXisoDir(FILE* fp,
                    uint64_t base_offset,
                    uint32_t dir_sector,
                    uint32_t dir_size,
                    const std::string& prefix,
                    std::vector<XisoFileEntry>& out_files,
                    std::string& out_error,
                    int depth = 0) {
    if (depth > 32) {
        out_error = "XISO directory nesting too deep";
        return false;
    }
    if (dir_size == 0) return true;
    if (dir_size > 16u * 1024u * 1024u) {
        out_error = "XISO directory table unexpectedly large";
        return false;
    }

    std::vector<uint8_t> table(dir_size);
    const uint64_t table_off = base_offset + static_cast<uint64_t>(dir_sector) * kXisoSectorSize;
    if (!Seek64(fp, table_off) || std::fread(table.data(), 1, dir_size, fp) != dir_size) {
        out_error = "Failed to read XISO directory table";
        return false;
    }

    // Iterative traversal of binary tree offsets (in 4-byte units).
    std::vector<uint32_t> stack;
    std::vector<uint8_t> visited(dir_size, 0);
    stack.push_back(0);

    while (!stack.empty()) {
        const uint32_t off = stack.back();
        stack.pop_back();
        if (off + 14u > dir_size) continue;
        if (visited[off]) continue;
        visited[off] = 1;

        const uint16_t left_sub = ReadU16LE(&table[off + 0]);
        const uint16_t right_sub = ReadU16LE(&table[off + 2]);
        const uint32_t start_sector = ReadU32LE(&table[off + 4]);
        const uint32_t entry_size = ReadU32LE(&table[off + 8]);
        const uint8_t  attrs = table[off + 12];
        const uint8_t  name_len = table[off + 13];

        if (left_sub != 0 && left_sub != 0xFFFFu) {
            const uint32_t loff = static_cast<uint32_t>(left_sub) * 4u;
            if (loff < dir_size) stack.push_back(loff);
        }
        if (right_sub != 0 && right_sub != 0xFFFFu) {
            const uint32_t roff = static_cast<uint32_t>(right_sub) * 4u;
            if (roff < dir_size) stack.push_back(roff);
        }

        if (name_len == 0 || off + 14u + name_len > dir_size) continue;
        std::string name(reinterpret_cast<const char*>(&table[off + 14u]), name_len);
        std::string rel = prefix.empty() ? name : (prefix + "/" + name);
        rel = SanitizeRelativePath(rel);
        if (rel.empty()) continue;

        if ((attrs & 0x10u) != 0) {
            // Directory
            if (!CollectXisoDir(fp, base_offset, start_sector, entry_size, rel, out_files, out_error, depth + 1)) {
                return false;
            }
        } else {
            out_files.push_back(XisoFileEntry{rel, start_sector, entry_size});
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Compact RFC 1951 DEFLATE Inflater (supports stored, fixed & dynamic Huffman)
// ---------------------------------------------------------------------------

struct BitStream {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         byte_pos = 0;
    uint32_t       bit_buf = 0;
    int            bit_cnt = 0;

    bool EnsureBits(int n) {
        while (bit_cnt < n) {
            if (byte_pos >= size) return false;
            bit_buf |= static_cast<uint32_t>(data[byte_pos++]) << bit_cnt;
            bit_cnt += 8;
        }
        return true;
    }

    uint32_t ReadBits(int n) {
        if (n == 0) return 0;
        if (!EnsureBits(n)) return 0;
        const uint32_t v = bit_buf & ((1u << n) - 1u);
        bit_buf >>= n;
        bit_cnt -= n;
        return v;
    }

    void AlignByte() {
        const int drop = bit_cnt & 7;
        bit_buf >>= drop;
        bit_cnt -= drop;
    }
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    int count[kMaxBits + 1]{};
    int symbols[288]{};

    bool Build(const int* lengths, int num_syms) {
        std::memset(count, 0, sizeof(count));
        for (int i = 0; i < num_syms; ++i) {
            if (lengths[i] < 0 || lengths[i] > kMaxBits) return false;
            count[lengths[i]]++;
        }
        count[0] = 0;
        int offs[kMaxBits + 1]{};
        int sum = 0;
        for (int bits = 1; bits <= kMaxBits; ++bits) {
            offs[bits] = sum;
            sum += count[bits];
        }
        for (int i = 0; i < num_syms; ++i) {
            if (lengths[i] != 0) {
                symbols[offs[lengths[i]]++] = i;
            }
        }
        return true;
    }

    int Decode(BitStream& bs) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            if (!bs.EnsureBits(1)) return -1;
            code |= static_cast<int>(bs.ReadBits(1));
            const int cnt = count[len];
            if (code - cnt < first) {
                return symbols[index + (code - first)];
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }
        return -1;
    }
};

bool InflateBuffer(const uint8_t* src, size_t src_len, std::vector<uint8_t>& dst, size_t expected_out) {
    static constexpr int kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr int kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr int kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr int kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static constexpr int kCodeLenOrder[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    dst.clear();
    if (expected_out > 0 && expected_out <= 256u * 1024u * 1024u) {
        dst.reserve(expected_out);
    }

    BitStream bs;
    bs.data = src;
    bs.size = src_len;

    bool bfinal = false;
    while (!bfinal) {
        if (!bs.EnsureBits(3)) return false;
        bfinal = bs.ReadBits(1) != 0;
        const uint32_t btype = bs.ReadBits(2);
        if (btype == 0) {
            // Uncompressed block
            bs.AlignByte();
            if (!bs.EnsureBits(32)) return false;
            const uint16_t len = static_cast<uint16_t>(bs.ReadBits(16));
            const uint16_t nlen = static_cast<uint16_t>(bs.ReadBits(16));
            if ((len ^ 0xFFFFu) != nlen) return false;
            // Drain any remaining buffered bytes back to byte_pos
            if (bs.bit_cnt > 0) {
                bs.byte_pos -= static_cast<size_t>(bs.bit_cnt / 8);
                bs.bit_buf = 0;
                bs.bit_cnt = 0;
            }
            if (bs.byte_pos + len > bs.size) return false;
            dst.insert(dst.end(), bs.data + bs.byte_pos, bs.data + bs.byte_pos + len);
            bs.byte_pos += len;
        } else if (btype == 1 || btype == 2) {
            HuffmanTree lit_tree{};
            HuffmanTree dist_tree{};
            if (btype == 1) {
                int lit_lens[288];
                int dist_lens[32];
                for (int i = 0; i <= 143; ++i) lit_lens[i] = 8;
                for (int i = 144; i <= 255; ++i) lit_lens[i] = 9;
                for (int i = 256; i <= 279; ++i) lit_lens[i] = 7;
                for (int i = 280; i <= 287; ++i) lit_lens[i] = 8;
                for (int i = 0; i < 32; ++i) dist_lens[i] = 5;
                if (!lit_tree.Build(lit_lens, 288) || !dist_tree.Build(dist_lens, 32)) return false;
            } else {
                if (!bs.EnsureBits(14)) return false;
                const int hlit = static_cast<int>(bs.ReadBits(5)) + 257;
                const int hdist = static_cast<int>(bs.ReadBits(5)) + 1;
                const int hclen = static_cast<int>(bs.ReadBits(4)) + 4;
                if (hlit > 286 || hdist > 30) return false;

                int cl_lens[19]{};
                for (int i = 0; i < hclen; ++i) {
                    if (!bs.EnsureBits(3)) return false;
                    cl_lens[kCodeLenOrder[i]] = static_cast<int>(bs.ReadBits(3));
                }
                HuffmanTree cl_tree{};
                if (!cl_tree.Build(cl_lens, 19)) return false;

                int all_lens[286 + 30]{};
                int idx = 0;
                while (idx < hlit + hdist) {
                    const int sym = cl_tree.Decode(bs);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        all_lens[idx++] = sym;
                    } else if (sym == 16) {
                        if (idx == 0 || !bs.EnsureBits(2)) return false;
                        const int rep = static_cast<int>(bs.ReadBits(2)) + 3;
                        const int val = all_lens[idx - 1];
                        if (idx + rep > hlit + hdist) return false;
                        for (int r = 0; r < rep; ++r) all_lens[idx++] = val;
                    } else if (sym == 17) {
                        if (!bs.EnsureBits(3)) return false;
                        const int rep = static_cast<int>(bs.ReadBits(3)) + 3;
                        if (idx + rep > hlit + hdist) return false;
                        for (int r = 0; r < rep; ++r) all_lens[idx++] = 0;
                    } else if (sym == 18) {
                        if (!bs.EnsureBits(7)) return false;
                        const int rep = static_cast<int>(bs.ReadBits(7)) + 11;
                        if (idx + rep > hlit + hdist) return false;
                        for (int r = 0; r < rep; ++r) all_lens[idx++] = 0;
                    } else {
                        return false;
                    }
                }
                if (!lit_tree.Build(all_lens, hlit) || !dist_tree.Build(all_lens + hlit, hdist)) {
                    return false;
                }
            }

            for (;;) {
                const int sym = lit_tree.Decode(bs);
                if (sym < 0) return false;
                if (sym < 256) {
                    dst.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else {
                    const int len_idx = sym - 257;
                    if (len_idx < 0 || len_idx >= 29) return false;
                    const int length = kLenBase[len_idx] + static_cast<int>(bs.ReadBits(kLenExtra[len_idx]));
                    const int dist_sym = dist_tree.Decode(bs);
                    if (dist_sym < 0 || dist_sym >= 30) return false;
                    const int dist = kDistBase[dist_sym] + static_cast<int>(bs.ReadBits(kDistExtra[dist_sym]));
                    if (dist <= 0 || static_cast<size_t>(dist) > dst.size()) return false;
                    for (int k = 0; k < length; ++k) {
                        const uint8_t b = dst[dst.size() - static_cast<size_t>(dist)];
                        dst.push_back(b);
                    }
                }
            }
        } else {
            return false;
        }
    }
    return true;
}

} // namespace

bool IsXisoImage(const std::string& iso_path, uint64_t* out_partition_offset) {
    FILE* fp = std::fopen(iso_path.c_str(), "rb");
    if (!fp) return false;

    uint8_t magic[20]{};
    bool found = false;
    for (uint64_t base : kXisoCandidateBases) {
        if (Seek64(fp, base + kXisoMagicOffset) &&
            std::fread(magic, 1, sizeof(magic), fp) == sizeof(magic) &&
            std::memcmp(magic, kXisoMagic, sizeof(kXisoMagic)) == 0) {
            if (out_partition_offset) *out_partition_offset = base;
            found = true;
            break;
        }
    }
    std::fclose(fp);
    return found;
}

bool ExtractXisoArchive(const std::string& iso_path,
                        const std::string& output_dir,
                        const ExtractProgressCallback& on_progress,
                        std::string& out_error) {
    uint64_t base_offset = 0;
    if (!IsXisoImage(iso_path, &base_offset)) {
        out_error = "Not a valid XISO image (MICROSOFT*XBOX*MEDIA header not found)";
        return false;
    }

    FILE* fp = std::fopen(iso_path.c_str(), "rb");
    if (!fp) {
        out_error = "Unable to open XISO image for reading";
        return false;
    }

    uint8_t header[28]{};
    if (!Seek64(fp, base_offset + kXisoMagicOffset) ||
        std::fread(header, 1, sizeof(header), fp) != sizeof(header)) {
        std::fclose(fp);
        out_error = "Failed to read XISO root header";
        return false;
    }

    const uint32_t root_sector = ReadU32LE(header + 20);
    const uint32_t root_size = ReadU32LE(header + 24);

    std::vector<XisoFileEntry> files;
    if (!CollectXisoDir(fp, base_offset, root_sector, root_size, "", files, out_error)) {
        std::fclose(fp);
        return false;
    }

    uint64_t total_bytes = 0;
    for (const auto& f : files) total_bytes += f.size;

    constexpr size_t kChunk = 256u * 1024u;
    std::vector<uint8_t> buf(kChunk);
    uint64_t done_bytes = 0;

    for (const auto& f : files) {
        const std::string dst_path = JoinPath(output_dir, f.rel_path);
        if (!EnsureParentDirectory(dst_path)) {
            std::fclose(fp);
            out_error = "Failed to create directory for " + f.rel_path;
            return false;
        }
        FILE* out = std::fopen(dst_path.c_str(), "wb");
        if (!out) {
            std::fclose(fp);
            out_error = "Failed to open output file " + dst_path;
            return false;
        }

        const uint64_t src_off = base_offset + f.sector * kXisoSectorSize;
        if (!Seek64(fp, src_off)) {
            std::fclose(out);
            std::fclose(fp);
            out_error = "Seek error reading XISO entry " + f.rel_path;
            return false;
        }

        uint64_t rem = f.size;
        while (rem > 0) {
            const size_t want = static_cast<size_t>(std::min<uint64_t>(rem, buf.size()));
            if (std::fread(buf.data(), 1, want, fp) != want ||
                std::fwrite(buf.data(), 1, want, out) != want) {
                std::fclose(out);
                std::fclose(fp);
                out_error = "I/O error extracting " + f.rel_path;
                return false;
            }
            rem -= want;
            done_bytes += want;
            if (on_progress) {
                on_progress(f.rel_path, done_bytes, total_bytes);
            }
        }
        std::fclose(out);
        if (f.size == 0 && on_progress) {
            on_progress(f.rel_path, done_bytes, total_bytes);
        }
    }

    std::fclose(fp);
    return true;
}

bool ExtractZipArchive(const std::string& zip_path,
                       const std::string& output_dir,
                       const ExtractProgressCallback& on_progress,
                       std::string& out_error) {
    uint64_t file_size = 0;
    if (!GetFileSize(zip_path, file_size) || file_size < 22u) {
        out_error = "ZIP file is missing or too small";
        return false;
    }

    FILE* fp = std::fopen(zip_path.c_str(), "rb");
    if (!fp) {
        out_error = "Unable to open ZIP archive";
        return false;
    }

    // Search for End of Central Directory (EOCD) in the last 65557 bytes.
    const size_t tail_len = static_cast<size_t>(std::min<uint64_t>(file_size, 65557u));
    std::vector<uint8_t> tail(tail_len);
    if (!Seek64(fp, file_size - tail_len) || std::fread(tail.data(), 1, tail_len, fp) != tail_len) {
        std::fclose(fp);
        out_error = "Failed to read ZIP trailer";
        return false;
    }

    int eocd_pos = -1;
    for (int i = static_cast<int>(tail_len) - 22; i >= 0; --i) {
        if (ReadU32LE(&tail[static_cast<size_t>(i)]) == 0x06054b50u) {
            eocd_pos = i;
            break;
        }
    }
    if (eocd_pos < 0) {
        std::fclose(fp);
        out_error = "ZIP End of Central Directory signature not found";
        return false;
    }

    const uint16_t num_entries = ReadU16LE(&tail[static_cast<size_t>(eocd_pos) + 10]);
    const uint32_t cd_size = ReadU32LE(&tail[static_cast<size_t>(eocd_pos) + 12]);
    const uint32_t cd_offset = ReadU32LE(&tail[static_cast<size_t>(eocd_pos) + 16]);

    std::vector<uint8_t> cd(cd_size);
    if (!Seek64(fp, cd_offset) || std::fread(cd.data(), 1, cd_size, fp) != cd_size) {
        std::fclose(fp);
        out_error = "Failed to read ZIP Central Directory";
        return false;
    }

    struct ZipEntry {
        std::string rel_path;
        uint16_t    method = 0;
        uint32_t    comp_size = 0;
        uint32_t    uncomp_size = 0;
        uint32_t    local_offset = 0;
        bool        is_dir = false;
    };

    std::vector<ZipEntry> entries;
    entries.reserve(num_entries);
    uint64_t total_uncomp = 0;
    size_t pos = 0;
    for (uint16_t i = 0; i < num_entries && pos + 46u <= cd.size(); ++i) {
        if (ReadU32LE(&cd[pos]) != 0x02014b50u) {
            std::fclose(fp);
            out_error = "Corrupt ZIP Central Directory header";
            return false;
        }
        const uint16_t method = ReadU16LE(&cd[pos + 10]);
        const uint32_t comp_size = ReadU32LE(&cd[pos + 20]);
        const uint32_t uncomp_size = ReadU32LE(&cd[pos + 24]);
        const uint16_t name_len = ReadU16LE(&cd[pos + 28]);
        const uint16_t extra_len = ReadU16LE(&cd[pos + 30]);
        const uint16_t comment_len = ReadU16LE(&cd[pos + 32]);
        const uint32_t local_off = ReadU32LE(&cd[pos + 42]);

        if (pos + 46u + name_len + extra_len + comment_len > cd.size()) break;
        std::string raw_name(reinterpret_cast<const char*>(&cd[pos + 46u]), name_len);
        pos += 46u + name_len + extra_len + comment_len;

        const bool is_dir = (!raw_name.empty() && (raw_name.back() == '/' || raw_name.back() == '\\'));
        const std::string clean = SanitizeRelativePath(raw_name);
        if (clean.empty()) continue;

        entries.push_back(ZipEntry{clean, method, comp_size, uncomp_size, local_off, is_dir});
        if (!is_dir) total_uncomp += uncomp_size;
    }

    constexpr size_t kChunk = 256u * 1024u;
    std::vector<uint8_t> chunk(kChunk);
    uint64_t done_bytes = 0;

    for (const auto& e : entries) {
        const std::string dst_path = JoinPath(output_dir, e.rel_path);
        if (e.is_dir) {
            EnsureDirectoryExists(dst_path);
            continue;
        }
        if (!EnsureParentDirectory(dst_path)) {
            std::fclose(fp);
            out_error = "Failed to create directory for " + e.rel_path;
            return false;
        }

        uint8_t lfh[30]{};
        if (!Seek64(fp, e.local_offset) || std::fread(lfh, 1, sizeof(lfh), fp) != sizeof(lfh) ||
            ReadU32LE(lfh) != 0x04034b50u) {
            std::fclose(fp);
            out_error = "Invalid ZIP local header for " + e.rel_path;
            return false;
        }
        const uint16_t l_name = ReadU16LE(lfh + 26);
        const uint16_t l_extra = ReadU16LE(lfh + 28);
        const uint64_t data_off = static_cast<uint64_t>(e.local_offset) + 30u + l_name + l_extra;

        if (!Seek64(fp, data_off)) {
            std::fclose(fp);
            out_error = "Seek failed for ZIP entry " + e.rel_path;
            return false;
        }

        FILE* out = std::fopen(dst_path.c_str(), "wb");
        if (!out) {
            std::fclose(fp);
            out_error = "Unable to create output file " + dst_path;
            return false;
        }

        if (e.method == 0) {
            // STORE - stream directly in 256 KB chunks
            uint32_t rem = e.comp_size;
            while (rem > 0) {
                const size_t want = std::min<size_t>(rem, chunk.size());
                if (std::fread(chunk.data(), 1, want, fp) != want ||
                    std::fwrite(chunk.data(), 1, want, out) != want) {
                    std::fclose(out);
                    std::fclose(fp);
                    out_error = "I/O error extracting stored ZIP entry " + e.rel_path;
                    return false;
                }
                rem -= static_cast<uint32_t>(want);
                done_bytes += want;
                if (on_progress) on_progress(e.rel_path, done_bytes, total_uncomp);
            }
        } else if (e.method == 8) {
            // DEFLATE
            std::vector<uint8_t> comp(e.comp_size);
            if (e.comp_size > 0 && std::fread(comp.data(), 1, e.comp_size, fp) != e.comp_size) {
                std::fclose(out);
                std::fclose(fp);
                out_error = "Read error for deflated ZIP entry " + e.rel_path;
                return false;
            }
            std::vector<uint8_t> uncomp;
            if (!InflateBuffer(comp.data(), comp.size(), uncomp, e.uncomp_size)) {
                std::fclose(out);
                std::fclose(fp);
                out_error = "DEFLATE decompression failed for " + e.rel_path;
                return false;
            }
            if (!uncomp.empty() && std::fwrite(uncomp.data(), 1, uncomp.size(), out) != uncomp.size()) {
                std::fclose(out);
                std::fclose(fp);
                out_error = "Write error for deflated ZIP entry " + e.rel_path;
                return false;
            }
            done_bytes += uncomp.size();
            if (on_progress) on_progress(e.rel_path, done_bytes, total_uncomp);
        } else {
            std::fclose(out);
            std::fclose(fp);
            out_error = "Unsupported ZIP compression method (" + std::to_string(e.method) + ") for " + e.rel_path;
            return false;
        }
        std::fclose(out);
    }

    std::fclose(fp);
    return true;
}

} // namespace orbis_provisioner
