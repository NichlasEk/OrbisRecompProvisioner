#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace orbis_provisioner {

/// Progress callback invoked during archive extraction: (current_file, bytes_done, bytes_total).
using ExtractProgressCallback = std::function<void(const std::string&, uint64_t, uint64_t)>;

/// Detect whether a file is an Xbox / Xbox 360 XISO image ("MICROSOFT*XBOX*MEDIA").
bool IsXisoImage(const std::string& iso_path, uint64_t* out_partition_offset = nullptr);

/// Extract all files from an XISO image into output_dir in 256 KB streaming chunks.
bool ExtractXisoArchive(const std::string& iso_path,
                        const std::string& output_dir,
                        const ExtractProgressCallback& on_progress,
                        std::string& out_error);

/// Extract all files from a ZIP archive (STORE & DEFLATE) into output_dir.
bool ExtractZipArchive(const std::string& zip_path,
                       const std::string& output_dir,
                       const ExtractProgressCallback& on_progress,
                       std::string& out_error);

} // namespace orbis_provisioner
