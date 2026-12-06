#include "platform/AppWindows.h"

#include <dwmapi.h>

#include <algorithm>

#include "core/WindowRules.h"
#include "platform/Tr.h"

namespace mm::app_windows {

namespace {

std::wstring className(HWND h) {
    wchar_t buf[128] = {};
    GetClassNameW(h, buf, 128);
    return buf;
}

std::wstring exeOfProcess(DWORD pid) {
    std::wstring name;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return name;
    wchar_t path[MAX_PATH * 2] = {};
    DWORD len = MAX_PATH * 2;
    if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
        std::wstring full(path, len);
        size_t slash = full.find_last_of(L"\\/");
        name = slash == std::wstring::npos ? full : full.substr(slash + 1);
    }
    CloseHandle(proc);
    return name;
}

// Store apps live in an ApplicationFrameHost frame; report the app inside it.
DWORD effectivePid(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (className(h) == L"ApplicationFrameWindow") {
        HWND core = FindWindowExW(h, nullptr, L"Windows.UI.Core.CoreWindow", nullptr);
        if (core) {
            DWORD inner = 0;
            GetWindowThreadProcessId(core, &inner);
            if (inner) pid = inner;
        }
    }
    return pid;
}

bool isClickThrough(HWND h) {
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    return (ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED);
}

bool isAltTabWindow(HWND h) {
    if (!IsWindowVisible(h) || isOwnWindow(h) || isCloaked(h)) return false;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    if (GetWindow(h, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    if (GetWindowTextLengthW(h) == 0) return false;
    std::wstring cls = className(h);
    if (cls == L"Progman" || cls == L"WorkerW" || cls == L"Shell_TrayWnd" || cls == L"Shell_SecondaryTrayWnd")
        return false;
    return true;
}

}  // namespace

bool isOwnWindow(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid == GetCurrentProcessId();
}

bool isCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}

HWND rootWindowAt(int x, int y) {
    POINT pt{x, y};
    HWND h = WindowFromPoint(pt);
    if (h) h = GetAncestor(h, GA_ROOT);
    if (h && !isOwnWindow(h)) return h;
    // Our pointer windows are click-through and normally skipped by hit testing;
    // walk the z-order by hand if one was reported anyway.
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (!IsWindowVisible(w) || isOwnWindow(w) || isCloaked(w) || isClickThrough(w)) continue;
        RECT r{};
        if (GetWindowRect(w, &r) && PtInRect(&r, pt)) return w;
    }
    return nullptr;
}

HWND appWindowAt(int x, int y) {
    HWND root = rootWindowAt(x, y);
    if (!root) return nullptr;
    std::wstring cls = className(root);
    LONG_PTR ex = GetWindowLongPtrW(root, GWL_EXSTYLE);
    // Menus and tooltips are not windows the user "uses".
    if (cls == L"#32768" || cls == L"tooltips_class32") return nullptr;
    if ((ex & WS_EX_TOOLWINDOW) && !GetWindow(root, GW_OWNER)) return nullptr;
    HWND owner = GetAncestor(root, GA_ROOTOWNER);
    return owner ? owner : root;
}

RectI frameRect(HWND hwnd) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(hwnd, &r);
    return {r.left, r.top, r.right, r.bottom};
}

bool describe(HWND hwnd, WindowInfo& out) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    out.hwnd = hwnd;
    out.exe = narrow(exeOfProcess(effectivePid(hwnd)));
    int len = GetWindowTextLengthW(hwnd);
    std::wstring title(static_cast<size_t>(len) + 1, L'\0');
    if (len > 0) GetWindowTextW(hwnd, title.data(), len + 1);
    title.resize(wcslen(title.c_str()));
    if (title.empty()) {
        std::wstring cls = className(hwnd);
        if (cls == L"Progman" || cls == L"WorkerW") title = tr(L"デスクトップ");
    }
    out.title = narrow(title);
    out.rect = frameRect(hwnd);
    out.minimized = IsIconic(hwnd) != FALSE;
    return true;
}

std::vector<WindowInfo> enumerate() {
    std::vector<WindowInfo> list;
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (!isAltTabWindow(w)) continue;
        WindowInfo info;
        if (describe(w, info)) list.push_back(std::move(info));
    }
    return list;
}

bool isShown(HWND hwnd) {
    return hwnd && IsWindow(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd) && !isCloaked(hwnd);
}

bool covers(HWND above, HWND below) {
    if (!above || !below || above == below || !isShown(above)) return false;
    RectI a = frameRect(above);
    RectI b = frameRect(below);
    RectI vs{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    vs.right = vs.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    vs.bottom = vs.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    // Only the part of `below` that is on screen matters.
    b = {std::max(b.left, vs.left), std::max(b.top, vs.top), std::min(b.right, vs.right), std::min(b.bottom, vs.bottom)};
    if (b.empty()) return true;
    if (!(a.left <= b.left && a.top <= b.top && a.right >= b.right && a.bottom >= b.bottom)) return false;
    // Is `above` really higher in the z-order?
    int guard = 0;
    for (HWND w = GetWindow(above, GW_HWNDNEXT); w && guard < 4096; w = GetWindow(w, GW_HWNDNEXT), ++guard) {
        if (w == below) return true;
    }
    return false;
}

HWND findMatching(const WindowTargetSettings& rule, HWND preferred) {
    WindowInfo info;
    if (preferred && describe(preferred, info) && windowMatchesRule(rule, info.exe, info.title)) return preferred;
    for (const auto& w : enumerate()) {
        if (windowMatchesRule(rule, w.exe, w.title)) return w.hwnd;
    }
    return nullptr;
}

std::string shortDescription(const WindowInfo& w) {
    std::string exe = w.exe;
    if (exe.size() > 4 && equalsNoCase(exe.substr(exe.size() - 4), ".exe")) exe.resize(exe.size() - 4);
    std::wstring title = widen(w.title);
    if (title.size() > 60) title = title.substr(0, 59) + L"…";
    if (exe.empty()) return narrow(title);
    return exe + " — " + narrow(title);
}

}  // namespace mm::app_windows
