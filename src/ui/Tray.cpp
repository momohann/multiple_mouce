#include "ui/Tray.h"

#include <shellapi.h>

#include "platform/GdiPlus.h"

namespace mm::ui {

namespace {
constexpr UINT kTrayId = 1;
}

HICON makeAppIcon(bool active, int size) {
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        float s = size / 20.0f;
        // Two overlapping arrows: "multiple pointers".
        const Gdiplus::PointF arrow[] = {{0, 0}, {0, 13}, {3.2f, 10.1f}, {5.4f, 15}, {7.4f, 14.1f}, {5.3f, 9.4f}, {9.4f, 9.4f}};
        auto draw = [&](float ox, float oy, Gdiplus::Color fill) {
            Gdiplus::PointF pts[7];
            for (int i = 0; i < 7; ++i) pts[i] = {(arrow[i].X + ox) * s, (arrow[i].Y + oy) * s};
            Gdiplus::SolidBrush b(fill);
            Gdiplus::Pen p(Gdiplus::Color(255, 0, 0, 0), std::max(1.0f, 1.1f * s));
            p.SetLineJoin(Gdiplus::LineJoinRound);
            g.FillPolygon(&b, pts, 7);
            g.DrawPolygon(&p, pts, 7);
        };
        Gdiplus::Color c1 = active ? Gdiplus::Color(255, 48, 128, 255) : Gdiplus::Color(255, 150, 150, 150);
        Gdiplus::Color c2 = active ? Gdiplus::Color(255, 255, 64, 64) : Gdiplus::Color(255, 200, 200, 200);
        draw(1.0f, 1.0f, c1);
        draw(8.5f, 3.5f, c2);
    }
    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

Tray::~Tray() { destroy(); }

bool Tray::create(HWND owner, UINT callbackMsg) {
    owner_ = owner;
    msg_ = callbackMsg;
    int size = GetSystemMetrics(SM_CXSMICON);
    if (!iconOn_) iconOn_ = makeAppIcon(true, size);
    if (!iconOff_) iconOff_ = makeAppIcon(false, size);
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = msg_;
    nid.hIcon = (enabled_ && active_) ? iconOn_ : iconOff_;
    wcscpy_s(nid.szTip, L"MultiMouse");
    created_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    return created_;
}

void Tray::destroy() {
    if (created_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = owner_;
        nid.uID = kTrayId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        created_ = false;
    }
    if (iconOn_) DestroyIcon(iconOn_);
    if (iconOff_) DestroyIcon(iconOff_);
    iconOn_ = iconOff_ = nullptr;
}

void Tray::recreate() {
    created_ = false;
    create(owner_, msg_);
}

void Tray::setState(bool enabled, bool active) {
    enabled_ = enabled;
    active_ = active;
    if (!created_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.hIcon = (enabled && active) ? iconOn_ : iconOff_;
    const wchar_t* tip = !enabled ? L"MultiMouse (無効)" : active ? L"MultiMouse (動作中)" : L"MultiMouse (一時停止中: ロック画面/UAC)";
    wcscpy_s(nid.szTip, tip);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void Tray::balloon(const std::wstring& title, const std::wstring& text) {
    if (!created_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_;
    nid.uID = kTrayId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

UINT Tray::showMenu(const TrayMenuModel& m) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SETTINGS, L"設定を開く(&S)");
    std::wstring toggle = L"有効(&E)";
    if (!m.toggleHotkey.empty()) toggle += L"\t" + m.toggleHotkey;
    AppendMenuW(menu, MF_STRING | (m.enabled ? MF_CHECKED : 0), IDM_TRAY_TOGGLE, toggle.c_str());
    std::wstring identify = L"ポインタの名前を表示(&N)";
    if (!m.identifyHotkey.empty()) identify += L"\t" + m.identifyHotkey;
    AppendMenuW(menu, MF_STRING, IDM_TRAY_IDENTIFY, identify.c_str());
    AppendMenuW(menu, MF_STRING, IDM_TRAY_HIGHLIGHT, L"すべてのポインタをハイライト(&H)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Window / tab / display limits per pointer.
    AppendMenuW(menu, MF_STRING | (m.confineSuspended ? MF_CHECKED : 0), IDM_TRAY_UNCONFINE,
                L"ウィンドウ・ディスプレイの制限を一時的に解除(&U)");
    HMENU pointersMenu = CreatePopupMenu();
    if (m.pointers.empty()) AppendMenuW(pointersMenu, MF_STRING | MF_GRAYED, 0, L"(ポインタがありません)");
    for (size_t i = 0; i < m.pointers.size(); ++i) {
        const TrayPointerItem& p = m.pointers[i];
        UINT base = IDM_TRAY_POINTER + static_cast<UINT>(i) * kTrayPointerStride;
        HMENU sub = CreatePopupMenu();
        std::wstring fixedLabel = L"使用するウィンドウ・タブ: " + (p.fixed ? p.fixedText : std::wstring(L"標準（固定しない）"));
        AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, fixedLabel.c_str());
        AppendMenuW(sub, MF_STRING | (!p.fixed ? MF_CHECKED : 0), base + TrayStandard,
                    L"固定しない（どのウィンドウでも使える）(&S)");
        if (!m.previousWindow.empty()) {
            std::wstring t = m.previousWindow;
            if (t.size() > 40) t = t.substr(0, 40) + L"…";
            std::wstring fix = L"「" + t + L"」に固定(&F)";
            AppendMenuW(sub, MF_STRING, base + TrayFixPrevious, fix.c_str());
        }
        AppendMenuW(sub, MF_STRING | (p.fixed ? 0 : MF_GRAYED) | (p.fixed && p.confine ? MF_CHECKED : 0), base + TrayConfine,
                    L"ウィンドウの外に出さない(&C)");
        AppendMenuW(sub, MF_STRING | (p.displaysLimited ? 0 : MF_GRAYED), base + TrayAllDisplays,
                    L"すべてのディスプレイで使えるようにする(&D)");
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING | (p.enabled ? MF_CHECKED : 0), base + TrayEnable, L"このポインタを使う(&E)");
        AppendMenuW(sub, MF_STRING, base + TraySettings, L"ウィンドウ・タブの設定を開く(&O)...");
        std::wstring title = p.name + (p.connected ? L"" : L"（未接続）");
        if (p.fixed) title += L" ― " + p.fixedText;
        if (title.size() > 60) title = title.substr(0, 60) + L"…";
        AppendMenuW(pointersMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), title.c_str());
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(pointersMenu), L"ポインタごとのウィンドウ・タブ(&W)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, L"終了(&X)");
    SetMenuDefaultItem(menu, IDM_TRAY_SETTINGS, FALSE);

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(owner_);
    UINT cmd = static_cast<UINT>(
        TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, owner_, nullptr));
    PostMessageW(owner_, WM_NULL, 0, 0);
    DestroyMenu(menu);  // destroys the submenus too
    return cmd;
}

}  // namespace mm::ui
