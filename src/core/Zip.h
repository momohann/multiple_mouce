// Minimal zip writer (stored entries, no compression) for the diagnostic report
// and the portable package. Platform independent.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mm {

uint32_t crc32(const void* data, size_t size, uint32_t crc = 0);

struct ZipTime {
    int year = 2026, month = 1, day = 1, hour = 0, minute = 0, second = 0;
};

class ZipWriter {
public:
    // `name` is a UTF-8 path with '/' separators.
    void add(const std::string& name, std::string_view data, const ZipTime& time = {});
    // Returns the complete archive. The writer can be reused afterwards.
    std::string finish();
    size_t count() const { return entries_.size(); }

private:
    struct Entry {
        std::string name;
        uint32_t crc = 0;
        uint32_t size = 0;
        uint32_t offset = 0;
        uint16_t time = 0;
        uint16_t date = 0;
    };
    std::string data_;
    std::vector<Entry> entries_;
};

// Reads the entries of a stored (uncompressed) zip; false for anything else.
struct ZipEntry {
    std::string name;
    std::string data;
};
bool readStoredZip(std::string_view zip, std::vector<ZipEntry>& out);

}  // namespace mm
