#include "ui/Tray.h"

#include <shellapi.h>

#include "platform/GdiPlus.h"
#include "platform/Tr.h"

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
    wcsncpy_s(nid.szTip, tipText().c_str(), _TRUNCATE);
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
    wcsncpy_s(nid.szTip, tipText().c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

std::wstring Tray::tipText() const {
    std::wstring tip = !enabled_ ? tr(L"MultiMouse (無効)")
                       : active_ ? tr(L"MultiMouse (動作中)")
                                 : tr(L"MultiMouse (停止中: ロック画面・UAC・セーフモード)");
    if (!note_.empty()) tip += L"\n" + note_;
    return tip;
}

void Tray::setNote(const std::wstring& note) {
    if (note == note_) return;
    note_ = note;
    setState(enabled_, active_);
}

void Tray::balloon(const std::wstring& title, const std::wstring& text, int tag) {
    if (!created_) return;
    balloonTag_ = tag;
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
    if (!m.updateVersion.empty()) {
        AppendMenuW(menu, MF_STRING, IDM_TRAY_UPDATE, trf(L"新しいバージョン %1 に更新(&V)...", {m.updateVersion}).c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SETTINGS, tr(L"設定を開く(&S)"));
    std::wstring toggle = tr(L"有効(&E)");
    if (!m.toggleHotkey.empty()) toggle += L"\t" + m.toggleHotkey;
    AppendMenuW(menu, MF_STRING | (m.enabled ? MF_CHECKED : 0), IDM_TRAY_TOGGLE, toggle.c_str());
    std::wstring identify = tr(L"ポインタの名前を表示(&N)");
    if (!m.identifyHotkey.empty()) identify += L"\t" + m.identifyHotkey;
    AppendMenuW(menu, MF_STRING, IDM_TRAY_IDENTIFY, identify.c_str());
    AppendMenuW(menu, MF_STRING, IDM_TRAY_HIGHLIGHT, tr(L"すべてのポインタをハイライト(&H)"));
    auto withKey = [](const wchar_t* text, const std::wstring& key) {
        std::wstring t = text;
        if (!key.empty()) t += L"\t" + key;
        return t;
    };
    if (m.gather) {
        AppendMenuW(menu, MF_STRING, IDM_TRAY_GATHER, withKey(tr(L"ポインタを集める(&G)"), m.gatherHotkey).c_str());
    }
    bool tools = m.annotation || m.spotlight || m.priority || m.macros;
    if (tools) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (m.annotation) {
        AppendMenuW(menu, MF_STRING | (m.annotating ? MF_CHECKED : 0), IDM_TRAY_ANNOTATE,
                    withKey(tr(L"書き込みモード(&D)"), m.annotateHotkey).c_str());
        AppendMenuW(menu, MF_STRING | (m.annotationShown ? 0 : MF_GRAYED), IDM_TRAY_ANNOTATE_CLEAR,
                    tr(L"書き込みをすべて消す(&C)"));
    }
    if (m.spotlight) {
        AppendMenuW(menu, MF_STRING | (m.spotlightOn ? MF_CHECKED : 0), IDM_TRAY_SPOTLIGHT,
                    withKey(tr(L"スポットライト(&L)"), m.spotlightHotkey).c_str());
        AppendMenuW(menu, MF_STRING | (m.magnifierOn ? MF_CHECKED : 0), IDM_TRAY_MAGNIFIER,
                    withKey(tr(L"拡大鏡(&Z)"), m.magnifierHotkey).c_str());
    }
    if (m.priority) {
        AppendMenuW(menu, MF_STRING | (m.othersLocked ? MF_CHECKED : 0), IDM_TRAY_LOCK_OTHERS,
                    withKey(tr(L"優先ポインタ以外のクリックを止める(&P)"), m.lockHotkey).c_str());
    }
    if (m.macros) {
        AppendMenuW(menu, MF_STRING | (m.macrosRunning ? 0 : MF_GRAYED), IDM_TRAY_MACRO_STOP,
                    withKey(tr(L"オートクリック・マクロをすべて止める(&A)"), m.macroStopHotkey).c_str());
    }
    if (m.profiles && !m.profileNames.empty()) {
        HMENU prof = CreatePopupMenu();
        AppendMenuW(prof, MF_STRING | (m.activeProfile < 0 ? MF_CHECKED : 0), IDM_TRAY_PROFILE_NONE,
                    tr(L"（プロファイルを使わない）"));
        for (size_t i = 0; i < m.profileNames.size() && i < 100; ++i) {
            AppendMenuW(prof, MF_STRING | (static_cast<int>(i) == m.activeProfile ? MF_CHECKED : 0),
                        IDM_TRAY_PROFILE + static_cast<UINT>(i), m.profileNames[i].c_str());
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(prof), tr(L"プロファイル(&R)"));
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Window / tab / display limits per pointer.
    AppendMenuW(menu, MF_STRING | (m.confineSuspended ? MF_CHECKED : 0), IDM_TRAY_UNCONFINE,
                tr(L"ウィンドウ・ディスプレイの制限を一時的に解除(&U)"));
    AppendMenuW(menu, MF_STRING, IDM_TRAY_CLEAR_LIMITS, tr(L"すべてのポインタの制限を完全に解除(&K)..."));
    HMENU pointersMenu = CreatePopupMenu();
    if (m.pointers.empty()) AppendMenuW(pointersMenu, MF_STRING | MF_GRAYED, 0, tr(L"(ポインタがありません)"));
    for (size_t i = 0; i < m.pointers.size(); ++i) {
        const TrayPointerItem& p = m.pointers[i];
        UINT base = IDM_TRAY_POINTER + static_cast<UINT>(i) * kTrayPointerStride;
        HMENU sub = CreatePopupMenu();
        std::wstring fixedLabel = tr(L"使用するウィンドウ・タブ: ") + (p.fixed ? p.fixedText : std::wstring(tr(L"標準（固定しない）")));
        AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, fixedLabel.c_str());
        AppendMenuW(sub, MF_STRING | (!p.fixed ? MF_CHECKED : 0), base + TrayStandard,
                    tr(L"固定しない（どのウィンドウでも使える）(&S)"));
        if (!m.previousWindow.empty()) {
            std::wstring t = m.previousWindow;
            if (t.size() > 40) t = t.substr(0, 40) + L"…";
            // A single '&' in a menu item marks the access key: double the title's.
            std::wstring escaped;
            for (wchar_t c : t) {
                escaped += c;
                if (c == L'&') escaped += L'&';
            }
            std::wstring fix = trf(L"「%1」に固定(&F)", {escaped});
            AppendMenuW(sub, MF_STRING, base + TrayFixPrevious, fix.c_str());
        }
        AppendMenuW(sub, MF_STRING | (p.fixed ? 0 : MF_GRAYED) | (p.fixed && p.confine ? MF_CHECKED : 0), base + TrayConfine,
                    tr(L"ウィンドウの外に出さない(&C)"));
        AppendMenuW(sub, MF_STRING | (p.displaysLimited ? 0 : MF_GRAYED), base + TrayAllDisplays,
                    tr(L"すべてのディスプレイで使えるようにする(&D)"));
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING | (p.enabled ? MF_CHECKED : 0), base + TrayEnable, tr(L"このポインタを使う(&E)"));
        AppendMenuW(sub, MF_STRING, base + TraySettings, tr(L"ウィンドウ・タブの設定を開く(&O)..."));
        std::wstring title = p.name + (p.connected ? L"" : tr(L"（未接続）"));
        if (p.fixed) title += L" ― " + p.fixedText;
        if (title.size() > 60) title = title.substr(0, 60) + L"…";
        AppendMenuW(pointersMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), title.c_str());
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(pointersMenu), tr(L"ポインタごとのウィンドウ・タブ(&W)"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (m.deviceTest) AppendMenuW(menu, MF_STRING, IDM_TRAY_DEVICE_TEST, tr(L"デバイステスト(&T)..."));
    AppendMenuW(menu, MF_STRING, IDM_TRAY_HELP, tr(L"ヘルプ（使い方）(&I)"));
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, tr(L"終了(&X)"));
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
