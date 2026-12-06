// Small helpers for building Win32 UIs in code with per-monitor DPI scaling.
// Controls are created with layout coordinates in 96-DPI units and are re-laid out
// when the window moves to a monitor with a different DPI.
#pragma once

#include <string>
#include <vector>

#include "core/Settings.h"
#include "platform/Win.h"

namespace mm::ui {

class Layout {
public:
    void init(HWND top);
    ~Layout();

    UINT dpi() const { return dpi_; }
    int px(int designUnits) const { return MulDiv(designUnits, static_cast<int>(dpi_), 96); }
    HFONT font() const { return font_; }
    HFONT boldFont() const { return bold_; }

    // Creates a child control at design coordinates (relative to `parent`).
    HWND add(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int x, int y, int w,
             int h, int id = 0);
    // Registers an existing child (e.g. a panel) for DPI relayout.
    void track(HWND hwnd, HWND parent, int x, int y, int w, int h);
    void move(HWND hwnd, int x, int y, int w, int h);
    void setBold(HWND hwnd);
    // Design rectangle a control was created / tracked with (false: unknown control).
    bool designRect(HWND hwnd, RECT& out) const;

    void onDpiChanged(UINT newDpi);

private:
    struct Item {
        HWND hwnd;
        HWND parent;
        RECT design;
        bool bold;
    };
    void createFonts();
    void apply(const Item& item);

    HWND top_ = nullptr;
    UINT dpi_ = 96;
    HFONT font_ = nullptr;
    HFONT bold_ = nullptr;
    std::vector<Item> items_;
};

// A plain child window that forwards control notifications to the top-level window
// so all handling can live in one place.
HWND createPanel(HWND parent);
void registerPanelClass();

// Helpers.
std::wstring getText(HWND hwnd);
void setText(HWND hwnd, const std::wstring& text);
void setCheck(HWND hwnd, int state);  // BST_*
int getCheck(HWND hwnd);
void comboAdd(HWND combo, const wchar_t* text);
void comboSelect(HWND combo, int index);
int comboSelected(HWND combo);
void sliderSetup(HWND slider, int minV, int maxV, int page = 0);
void sliderSet(HWND slider, int v);
int sliderGet(HWND slider);

// The face used for the UI text: Japanese is easier to read in Meiryo UI than in the
// thin Yu Gothic UI Windows uses by default (when Meiryo UI is installed).
void preferReadableFace(LOGFONTW& lf);

// Short name of a device kind for lists ("マウス", "ペン" ...), translated.
const wchar_t* deviceKindText(DeviceKind k);

}  // namespace mm::ui
