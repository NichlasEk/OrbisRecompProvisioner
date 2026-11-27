#pragma once

#include <cstdint>
#include <string>

namespace orbis_provisioner {

/// Create directory and all missing parent directories (mkdir -p).
bool EnsureDirectoryExists(const std::string& dir_path);

/// Create parent directories for a file path.
bool EnsureParentDirectory(const std::string& file_path);

/// Sanitize a relative path from HTTP headers or archive entries.
/// Converts backslashes to '/', strips leading slashes, rejects ".." traversal.
/// Returns empty string if the path is unsafe or invalid.
std::string SanitizeRelativePath(const std::string& raw);

/// Join base directory and relative path cleanly.
std::string JoinPath(const std::string& base, const std::string& rel);

/// Case-insensitive suffix check (e.g., ".iso", ".xiso", ".zip").
bool HasExtensionIgnoreCase(const std::string& path, const std::string& ext);

/// Query file existence and size (returns false if missing or not a regular file).
bool GetFileSize(const std::string& path, uint64_t& out_size);

/// Remove a file if it exists (ignores ENOENT).
bool RemoveFileIfExists(const std::string& path);

} // namespace orbis_provisioner
