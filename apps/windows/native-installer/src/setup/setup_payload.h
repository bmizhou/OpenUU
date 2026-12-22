#pragma once
// Reads the solid XZ/LZMA2 payload appended to the setup bootstrapper.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace openuu::setup {

struct PayloadFile {
    std::wstring path;
    uint64_t size = 0;
    std::string sha256;
    uint64_t mtime = 0;
};

struct PayloadInfo {
    std::string version;
    std::string channel;
    uint64_t min_windows_build = 0;
    std::vector<PayloadFile> files;
    uint64_t payload_offset = 0;
    uint64_t payload_size = 0;
    uint64_t total_bytes = 0;
};

struct ExtractProgress {
    uint64_t done_bytes = 0;
    uint64_t total_bytes = 0;
    const PayloadFile* current = nullptr;
};

using ProgressCallback = std::function<bool(const ExtractProgress&)>;

class Payload {
public:
    bool Open(const std::filesystem::path& image, std::wstring& error);
    const PayloadInfo& Info() const { return info_; }

    bool ExtractTo(const std::filesystem::path& target, const ProgressCallback& progress,
                   std::wstring& error);

private:
    bool ReadManifest(std::wstring& error);
    std::filesystem::path image_;
    PayloadInfo info_;
};

}  // namespace openuu::setup
