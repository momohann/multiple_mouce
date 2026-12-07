// SHA-256 (FIPS 180-4), used to verify downloaded updates. Platform independent.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace mm {

class Sha256 {
public:
    Sha256();
    void update(const void* data, size_t size);
    std::array<uint8_t, 32> digest();  // finishes; call once
    std::string hexDigest();

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t bufLen_ = 0;
    uint64_t total_ = 0;
};

std::string sha256Hex(std::string_view data);

}  // namespace mm
