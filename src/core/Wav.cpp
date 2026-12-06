#include "core/Wav.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace mm {

namespace {
constexpr int kRate = 22050;
constexpr double kPi = 3.14159265358979323846;

void put16(std::string& s, uint32_t v) {
    s.push_back(static_cast<char>(v & 0xFF));
    s.push_back(static_cast<char>((v >> 8) & 0xFF));
}
void put32(std::string& s, uint32_t v) {
    put16(s, v & 0xFFFF);
    put16(s, v >> 16);
}
}  // namespace

std::string makeClickWav(ClickSound kind, int volumePercent, int variant) {
    if (kind == ClickSound::Off || kind == ClickSound::File) return {};
    double volume = std::fmax(0.0, std::fmin(1.0, volumePercent / 100.0));
    int v = variant < 0 ? -variant : variant;
    double pitch = 1.0 + 0.12 * (v % 6);
    double seconds = 0.03;
    switch (kind) {
        case ClickSound::Click: seconds = 0.012; break;
        case ClickSound::Tick: seconds = 0.03; break;
        case ClickSound::Pop: seconds = 0.05; break;
        case ClickSound::Bell: seconds = 0.22; break;
        default: break;
    }
    int n = static_cast<int>(seconds * kRate);
    std::vector<int16_t> samples(static_cast<size_t>(n));
    uint32_t noise = 0x12345678u + static_cast<uint32_t>(v);
    for (int i = 0; i < n; ++i) {
        double t = static_cast<double>(i) / kRate;
        double x = 0.0;
        switch (kind) {
            case ClickSound::Click: {
                noise = noise * 1664525u + 1013904223u;
                double white = static_cast<double>(noise >> 8) / 8388608.0 - 1.0;
                x = white * std::exp(-t * 600.0) + 0.5 * std::sin(2 * kPi * 2400.0 * pitch * t) * std::exp(-t * 400.0);
                break;
            }
            case ClickSound::Tick:
                x = std::sin(2 * kPi * 1500.0 * pitch * t) * std::exp(-t * 160.0);
                break;
            case ClickSound::Pop: {
                double f = (700.0 - 9000.0 * t) * pitch;
                x = std::sin(2 * kPi * std::fmax(f, 120.0) * t) * std::exp(-t * 70.0);
                break;
            }
            case ClickSound::Bell:
                x = (0.7 * std::sin(2 * kPi * 880.0 * pitch * t) + 0.3 * std::sin(2 * kPi * 1320.0 * pitch * t)) *
                    std::exp(-t * 18.0);
                break;
            default:
                break;
        }
        // Short fade in / out against clicks of the sound itself.
        double edge = std::fmin(1.0, std::fmin(i / 40.0, (n - 1 - i) / 40.0));
        double s = x * volume * edge * 0.8;
        if (s > 1.0) s = 1.0;
        if (s < -1.0) s = -1.0;
        samples[static_cast<size_t>(i)] = static_cast<int16_t>(std::lround(s * 32767.0));
    }
    std::string w;
    uint32_t dataBytes = static_cast<uint32_t>(samples.size() * 2);
    w += "RIFF";
    put32(w, 36 + dataBytes);
    w += "WAVEfmt ";
    put32(w, 16);
    put16(w, 1);  // PCM
    put16(w, 1);  // mono
    put32(w, kRate);
    put32(w, kRate * 2);
    put16(w, 2);
    put16(w, 16);
    w += "data";
    put32(w, dataBytes);
    for (int16_t s : samples) put16(w, static_cast<uint16_t>(s));
    return w;
}

}  // namespace mm
