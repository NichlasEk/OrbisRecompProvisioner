#include "fs_utils.h"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <vector>

namespace orbis_provisioner {

bool EnsureDirectoryExists(const std::string& dir_path) {
    if (dir_path.empty()) return false;
    std::string cur;
    cur.reserve(dir_path.size());

    size_t i = 0;
    if (dir_path[0] == '/') {
        cur.push_back('/');
        i = 1;
    }
    while (i < dir_path.size()) {
        while (i < dir_path.size() && dir_path[i] == '/') ++i;
        if (i >= dir_path.size()) break;
        const size_t start = i;
        while (i < dir_path.size() && dir_path[i] != '/') ++i;
        if (!cur.empty() && cur.back() != '/') cur.push_back('/');
        cur.append(dir_path, start, i - start);
        if (mkdir(cur.c_str(), 0777) != 0 && errno != EEXIST) {
            struct stat st {};
            if (stat(cur.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
                return false;
            }
        }
    }
    return true;
}

bool EnsureParentDirectory(const std::string& file_path) {
    const size_t slash = file_path.find_last_of('/');
    if (slash == std::string::npos || slash == 0) {
        return true;
    }
    return EnsureDirectoryExists(file_path.substr(0, slash));
}

std::string SanitizeRelativePath(const std::string& raw) {
    std::string clean;
    clean.reserve(raw.size());
    for (char c : raw) {
        if (c == '\0' || c == '\r' || c == '\n') return {};
        clean.push_back(c == '\\' ? '/' : c);
    }

    // Split on '/' and reject any ".." or empty segments.
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < clean.size()) {
        while (i < clean.size() && clean[i] == '/') ++i;
        if (i >= clean.size()) break;
        const size_t start = i;
        while (i < clean.size() && clean[i] != '/') ++i;
        std::string seg = clean.substr(start, i - start);
        if (seg == ".") continue;
        if (seg == "..") return {};
        // Reject Windows drive letters like "C:"
        if (parts.empty() && seg.size() >= 2 && seg[1] == ':') return {};
        parts.push_back(std::move(seg));
    }
    if (parts.empty()) return {};

    std::string out;
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k > 0) out.push_back('/');
        out += parts[k];
    }
    return out;
}

std::string JoinPath(const std::string& base, const std::string& rel) {
    if (base.empty()) return rel;
    if (rel.empty()) return base;
    if (base.back() == '/') return base + rel;
    return base + "/" + rel;
}

bool HasExtensionIgnoreCase(const std::string& path, const std::string& ext) {
    if (path.size() < ext.size()) return false;
    const size_t off = path.size() - ext.size();
    for (size_t i = 0; i < ext.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(path[off + i])) !=
            std::tolower(static_cast<unsigned char>(ext[i]))) {
            return false;
        }
    }
    return true;
}

bool GetFileSize(const std::string& path, uint64_t& out_size) {
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) {
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        return false;
    }
#ifdef __ORBIS__
    // Use the stream offset for large uploads, independent of libc's stat layout.
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    const auto end = fseeko(file, 0, SEEK_END) ? -1 : ftello(file);
    std::fclose(file);
    if (end < 0) return false;
    out_size = static_cast<uint64_t>(end);
#else
    out_size = static_cast<uint64_t>(st.st_size);
#endif
    return true;
}

bool RemoveFileIfExists(const std::string& path) {
    if (std::remove(path.c_str()) == 0) {
        return true;
    }
    return errno == ENOENT;
}

} // namespace orbis_provisioner
