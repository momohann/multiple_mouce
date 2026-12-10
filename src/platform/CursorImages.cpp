#include "platform/CursorImages.h"

#include <cmath>
#include <map>
#include <mutex>

#include "platform/GdiPlus.h"
#include "platform/Log.h"

namespace mm::cursor_images {

namespace {

// OCR_* / IDC_* id of each Windows role (Drag has none).
const DWORD kRoleIds[kCursorRoleCount] = {
    32512,  // Normal      OCR_NORMAL
    32651,  // Help        OCR_HELP
    32650,  // Working     OCR_APPSTARTING
    32514,  // Busy        OCR_WAIT
    32515,  // Precision   OCR_CROSS
    32513,  // Text        OCR_IBEAM
    32631,  // Handwriting IDC_PEN
    32648,  // Unavailable OCR_NO
    32645,  // SizeNS      OCR_SIZENS
    32644,  // SizeWE      OCR_SIZEWE
    32642,  // SizeNWSE    OCR_SIZENWSE
    32643,  // SizeNESW    OCR_SIZENESW
    32646,  // Move        OCR_SIZEALL
    32516,  // Alternate   OCR_UP
    32649,  // Link        OCR_HAND
    32671,  // Location    OCR_PIN
    32672,  // Person      OCR_PERSON
    0,      // Drag
};

std::mutex g_mutex;
HCURSOR g_shared[kCursorRoleCount] = {};  // shared system handles (what applications set)
Image g_saved[kCursorRoleCount];           // copies taken before the cursor was hidden
std::map<std::pair<int, int>, Image> g_cache;
int g_baseSize = 32;
bool g_initDone = false;

bool transparent(const Image& img) {
    for (uint32_t p : img.px) {
        if (p >> 24) return false;
    }
    return true;
}

std::wstring schemePath(CursorRole role) {
    std::wstring name = widen(registryName(role));
    if (name.empty()) return {};
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", name.c_str(), RRF_RT_REG_SZ, nullptr, buf, &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    return buf;
}

int readBaseSize() {
    DWORD v = 0;
    DWORD size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", L"CursorBaseSize", RRF_RT_REG_DWORD, nullptr, &v,
                     &size) != ERROR_SUCCESS) {
        return 32;
    }
    return std::clamp(static_cast<int>(v), 32, 256);
}

Image fromCursorFile(const std::wstring& path, int px) {
    Image img;
    HANDLE h = LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, px, px, LR_LOADFROMFILE);
    if (!h) return img;
    iconToImage(static_cast<HICON>(h), img);
    DestroyCursor(static_cast<HCURSOR>(h));
    return img;
}

}  // namespace

bool iconToImage(HICON icon, Image& out) {
    out = Image{};
    ICONINFO ii{};
    if (!GetIconInfo(icon, &ii)) return false;
    HDC dc = GetDC(nullptr);
    BITMAP bm{};
    GetObjectW(ii.hbmMask, sizeof(bm), &bm);
    int w = bm.bmWidth;
    int h = ii.hbmColor ? bm.bmHeight : bm.bmHeight / 2;  // monochrome: AND + XOR stacked

    auto readBits = [&](HBITMAP hb, int height, std::vector<uint32_t>& px) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -height;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        px.assign(static_cast<size_t>(w) * static_cast<size_t>(height), 0);
        return GetDIBits(dc, hb, 0, static_cast<UINT>(height), px.data(), &bi, DIB_RGB_COLORS) != 0;
    };

    bool ok = false;
    if (w > 0 && h > 0 && w <= 1024 && h <= 1024) {
        size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
        out.px.assign(n, 0);
        std::vector<uint32_t> mask;
        bool okMask = readBits(ii.hbmMask, ii.hbmColor ? h : h * 2, mask);
        if (ii.hbmColor) {
            std::vector<uint32_t> color;
            if (readBits(ii.hbmColor, h, color) && okMask) {
                bool hasAlpha = false;
                for (uint32_t p : color) {
                    if (p >> 24) {
                        hasAlpha = true;
                        break;
                    }
                }
                for (size_t i = 0; i < n; ++i) {
                    uint32_t p = color[i];
                    if (!hasAlpha) {
                        bool clear = (mask[i] & 0x00FFFFFF) != 0;
                        p = clear ? 0 : (p | 0xFF000000u);
                    } else if ((p >> 24) == 0) {
                        p = 0;  // icon alpha is straight (not premultiplied)
                    }
                    out.px[i] = p;
                }
                ok = true;
            }
        } else if (okMask) {
            for (size_t i = 0; i < n; ++i) {
                bool andBit = (mask[i] & 0x00FFFFFF) != 0;
                bool xorBit = (mask[n + i] & 0x00FFFFFF) != 0;
                if (andBit && !xorBit) {
                    out.px[i] = 0;  // transparent
                } else if (!andBit && !xorBit) {
                    out.px[i] = 0xFF000000u;  // black
                } else if (!andBit && xorBit) {
                    out.px[i] = 0xFFFFFFFFu;  // white
                } else {
                    // Inverts the screen: drawn light so it takes the pointer color,
                    // tint() adds a dark outline.
                    out.px[i] = 0xFFFFFFFFu;
                    out.inverting = true;
                }
            }
            ok = true;
        }
        if (ok) {
            out.w = w;
            out.h = h;
            out.hotX = static_cast<int>(ii.xHotspot);
            out.hotY = static_cast<int>(ii.yHotspot);
        } else {
            out.px.clear();
        }
    }
    ReleaseDC(nullptr, dc);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return ok;
}

Image scaled(const Image& in, int w, int h) {
    if (!in.valid() || w <= 0 || h <= 0) return Image{};
    if (w == in.w && h == in.h) return in;
    Image out;
    out.w = w;
    out.h = h;
    out.inverting = in.inverting;
    out.hotX = static_cast<int>(std::lround(in.hotX * static_cast<double>(w) / in.w));
    out.hotY = static_cast<int>(std::lround(in.hotY * static_cast<double>(h) / in.h));
    out.px.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    // Premultiply for filtering, then back to straight alpha.
    std::vector<uint32_t> src(in.px);
    for (auto& p : src) {
        uint32_t a = p >> 24;
        auto m = [a](uint32_t c) { return c * a / 255; };
        p = (a << 24) | (m((p >> 16) & 0xFF) << 16) | (m((p >> 8) & 0xFF) << 8) | m(p & 0xFF);
    }
    Gdiplus::Bitmap source(in.w, in.h, in.w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(src.data()));
    Gdiplus::Bitmap target(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(out.px.data()));
    {
        Gdiplus::Graphics g(&target);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        Gdiplus::ImageAttributes attr;
        attr.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        g.DrawImage(&source, Gdiplus::Rect(0, 0, w, h), 0, 0, in.w, in.h, Gdiplus::UnitPixel, &attr);
    }
    for (auto& p : out.px) {
        uint32_t a = p >> 24;
        if (a == 0) {
            p = 0;
            continue;
        }
        auto un = [a](uint32_t c) { return std::min<uint32_t>(255, c * 255 / a); };
        p = (a << 24) | (un((p >> 16) & 0xFF) << 16) | (un((p >> 8) & 0xFF) << 8) | un(p & 0xFF);
    }
    return out;
}

void tint(Image& img, const Color& light, const Color& dark) {
    if (!img.valid()) return;
    for (auto& p : img.px) {
        uint32_t a = p >> 24;
        if (a == 0) continue;
        int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
        int mx = std::max({r, g, b});
        int mn = std::min({r, g, b});
        if (mx > 0 && (mx - mn) * 100 / mx > 25) continue;  // colored: keep
        double l = (0.299 * r + 0.587 * g + 0.114 * b) / 255.0;
        auto mix = [l](uint8_t d, uint8_t li) {
            return static_cast<uint32_t>(std::lround(d * (1.0 - l) + li * l));
        };
        p = (a << 24) | (mix(dark.r, light.r) << 16) | (mix(dark.g, light.g) << 8) | mix(dark.b, light.b);
    }
    if (img.inverting) {
        // The screen-inverting I-beam has no outline of its own.
        std::vector<uint32_t> src(img.px);
        uint32_t edge = 0xFF000000u | (uint32_t(dark.r) << 16) | (uint32_t(dark.g) << 8) | dark.b;
        for (int y = 0; y < img.h; ++y) {
            for (int x = 0; x < img.w; ++x) {
                size_t i = static_cast<size_t>(y) * img.w + x;
                if (src[i] >> 24) continue;
                bool touching = false;
                for (int dy = -1; dy <= 1 && !touching; ++dy) {
                    for (int dx = -1; dx <= 1 && !touching; ++dx) {
                        int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= img.w || ny >= img.h) continue;
                        if (src[static_cast<size_t>(ny) * img.w + nx] >> 24) touching = true;
                    }
                }
                if (touching) img.px[i] = edge;
            }
        }
    }
}

void init() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_baseSize = readBaseSize();
    for (int i = 0; i < kCursorRoleCount; ++i) {
        if (!kRoleIds[i]) continue;
        g_shared[i] = LoadCursorW(nullptr, MAKEINTRESOURCEW(kRoleIds[i]));
        if (g_initDone && g_saved[i].valid()) continue;  // keep the copies taken while visible
        g_saved[i] = Image{};
        if (!g_shared[i]) continue;
        if (HCURSOR copy = static_cast<HCURSOR>(CopyImage(g_shared[i], IMAGE_CURSOR, 0, 0, 0))) {
            Image img;
            if (iconToImage(copy, img) && !transparent(img)) g_saved[i] = std::move(img);
            DestroyCursor(copy);
        }
    }
    g_cache.clear();
    g_initDone = true;
}

void refresh() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_baseSize = readBaseSize();
    g_cache.clear();
}

CursorRole roleOf(HCURSOR cursor) {
    if (!cursor) return CursorRole::Normal;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (int i = 0; i < kCursorRoleCount; ++i) {
        if (g_shared[i] && g_shared[i] == cursor) return static_cast<CursorRole>(i);
    }
    return CursorRole::Normal;
}

bool systemRoleOf(HCURSOR cursor, CursorRole& out) {
    if (!cursor) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (int i = 0; i < kCursorRoleCount; ++i) {
        if (g_shared[i] && g_shared[i] == cursor) {
            out = static_cast<CursorRole>(i);
            return true;
        }
    }
    return false;
}

int baseSize() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_baseSize;
}

bool windowsCursor(CursorRole role, int px, Image& out) {
    if (role == CursorRole::Drag || role == CursorRole::Count) role = CursorRole::Normal;
    px = std::clamp(px, 8, 512);
    int idx = static_cast<int>(role);
    std::lock_guard<std::mutex> lock(g_mutex);
    auto key = std::make_pair(idx, px);
    auto it = g_cache.find(key);
    if (it == g_cache.end()) {
        Image img;
        // 1. The file of the user's pointer scheme, loaded at the wanted size.
        std::wstring path = schemePath(role);
        if (!path.empty()) {
            img = fromCursorFile(path, px);
            if (img.valid() && transparent(img)) img = Image{};
            if (img.valid() && (img.w != px || img.h != px)) img = scaled(img, px, px);
        }
        // 2. The copy of the system cursor taken while it was visible.
        if (!img.valid() && g_saved[idx].valid()) {
            const Image& s = g_saved[idx];
            int nominal = std::max(s.w, s.h);
            int w = std::max(1, s.w * px / nominal);
            int h = std::max(1, s.h * px / nominal);
            img = scaled(s, w, h);
        }
        // 3. Windows' built-in image.
        if (!img.valid() && kRoleIds[idx]) {
            if (HANDLE h = LoadImageW(nullptr, MAKEINTRESOURCEW(kRoleIds[idx]), IMAGE_CURSOR, px, px, 0)) {
                Image tmp;
                if (iconToImage(static_cast<HICON>(h), tmp) && !transparent(tmp)) img = std::move(tmp);
                DestroyCursor(static_cast<HCURSOR>(h));
            }
        }
        if (!img.valid() && role != CursorRole::Normal) logf("cursor image for %s unavailable", toString(role));
        it = g_cache.emplace(key, std::move(img)).first;
    }
    if (!it->second.valid()) return false;
    out = it->second;
    return true;
}

}  // namespace mm::cursor_images
