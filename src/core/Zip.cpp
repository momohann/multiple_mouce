#include "core/Zip.h"

#include <array>

namespace mm {

namespace {
const std::array<uint32_t, 256>& crcTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    return table;
}

void put16(std::string& s, uint32_t v) {
    s.push_back(static_cast<char>(v & 0xFF));
    s.push_back(static_cast<char>((v >> 8) & 0xFF));
}
void put32(std::string& s, uint32_t v) {
    put16(s, v & 0xFFFF);
    put16(s, (v >> 16) & 0xFFFF);
}
uint32_t get16(std::string_view s, size_t at) {
    return static_cast<uint32_t>(static_cast<unsigned char>(s[at])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 1])) << 8);
}
uint32_t get32(std::string_view s, size_t at) { return get16(s, at) | (get16(s, at + 2) << 16); }
}  // namespace

uint32_t crc32(const void* data, size_t size, uint32_t crc) {
    const auto& t = crcTable();
    const auto* p = static_cast<const unsigned char*>(data);
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = t[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void ZipWriter::add(const std::string& name, std::string_view data, const ZipTime& t) {
    Entry e;
    e.name = name;
    e.crc = crc32(data.data(), data.size());
    e.size = static_cast<uint32_t>(data.size());
    e.offset = static_cast<uint32_t>(data_.size());
    int year = t.year < 1980 ? 1980 : t.year;
    e.time = static_cast<uint16_t>((t.hour << 11) | (t.minute << 5) | (t.second / 2));
    e.date = static_cast<uint16_t>(((year - 1980) << 9) | (t.month << 5) | t.day);

    put32(data_, 0x04034b50);  // local file header
    put16(data_, 20);          // version needed
    put16(data_, 0x0800);      // flags: UTF-8 names
    put16(data_, 0);           // stored
    put16(data_, e.time);
    put16(data_, e.date);
    put32(data_, e.crc);
    put32(data_, e.size);
    put32(data_, e.size);
    put16(data_, static_cast<uint32_t>(e.name.size()));
    put16(data_, 0);
    data_ += e.name;
    data_.append(data.data(), data.size());
    entries_.push_back(std::move(e));
}

std::string ZipWriter::finish() {
    std::string out = std::move(data_);
    uint32_t dirStart = static_cast<uint32_t>(out.size());
    for (const auto& e : entries_) {
        put32(out, 0x02014b50);  // central directory header
        put16(out, 20);          // made by
        put16(out, 20);          // needed
        put16(out, 0x0800);
        put16(out, 0);
        put16(out, e.time);
        put16(out, e.date);
        put32(out, e.crc);
        put32(out, e.size);
        put32(out, e.size);
        put16(out, static_cast<uint32_t>(e.name.size()));
        put16(out, 0);  // extra
        put16(out, 0);  // comment
        put16(out, 0);  // disk
        put16(out, 0);  // internal attributes
        put32(out, 0);  // external attributes
        put32(out, e.offset);
        out += e.name;
    }
    uint32_t dirSize = static_cast<uint32_t>(out.size()) - dirStart;
    put32(out, 0x06054b50);  // end of central directory
    put16(out, 0);
    put16(out, 0);
    put16(out, static_cast<uint32_t>(entries_.size()));
    put16(out, static_cast<uint32_t>(entries_.size()));
    put32(out, dirSize);
    put32(out, dirStart);
    put16(out, 0);
    entries_.clear();
    data_.clear();
    return out;
}

bool readStoredZip(std::string_view zip, std::vector<ZipEntry>& out) {
    out.clear();
    size_t pos = 0;
    while (pos + 30 <= zip.size() && get32(zip, pos) == 0x04034b50) {
        uint32_t flags = get16(zip, pos + 6);
        uint32_t method = get16(zip, pos + 8);
        uint32_t crc = get32(zip, pos + 14);
        uint32_t size = get32(zip, pos + 18);
        uint32_t nameLen = get16(zip, pos + 26);
        uint32_t extraLen = get16(zip, pos + 28);
        if (method != 0 || (flags & 0x08) != 0) return false;
        size_t dataAt = pos + 30 + nameLen + extraLen;
        if (dataAt + size > zip.size()) return false;
        ZipEntry e;
        e.name = std::string(zip.substr(pos + 30, nameLen));
        e.data = std::string(zip.substr(dataAt, size));
        if (crc32(e.data.data(), e.data.size()) != crc) return false;
        out.push_back(std::move(e));
        pos = dataAt + size;
    }
    return pos + 4 <= zip.size() && (get32(zip, pos) == 0x02014b50 || get32(zip, pos) == 0x06054b50);
}

}  // namespace mm
