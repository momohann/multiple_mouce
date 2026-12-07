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
    // Design units (96 DPI at 100 %) to pixels: the monitor's DPI and the window's own
    // size setting (percent, text and controls together).
    int px(int designUnits) const { return MulDiv(designUnits, static_cast<int>(dpi_) * scale_, 96 * 100); }
    int scale() const { return scale_; }
    void setScale(int percent);       // then relayout()
    void setSpacing(double factor);   // room between the rows of scrolling pages; then relayout()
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
    template <class F>
    void forEach(F f) const {
        for (const auto& it : items_) f(it.hwnd);
    }

    // A panel whose children scroll (scroll bars when they do not fit, the wheel).
    // Its rows are spread by the spacing. Call before adding its children.
    void makeScrollable(HWND panel);
    // Scroll range after the panel was resized or its children were shown / hidden.
    void updateScroll(HWND panel);
    void updateAllScroll();
    void scrollTo(HWND panel, int x, int y);  // pixels
    void onScroll(HWND panel, bool vertical, int code);
    void onWheel(HWND panel, bool vertical, int delta);
    // Scrolls the page of `ctrl` so that it can be seen (keyboard focus moved to it).
    void ensureVisible(HWND ctrl);

    void onDpiChanged(UINT newDpi);
    void relayout();  // fonts and positions again (DPI, size or spacing changed)

private:
    struct Item {
        HWND hwnd;
        HWND parent;
        RECT design;
        bool bold;
    };
    struct Scroller {
        int x = 0, y = 0;   // scrolled by (pixels)
        int wheel = 0;      // part of a wheel notch not used yet
    };
    void createFonts();
    void apply(const Item& item);
    Scroller* scroller(HWND panel);

    HWND top_ = nullptr;
    UINT dpi_ = 96;
    int scale_ = 100;
    double spacing_ = 1.0;
    HFONT font_ = nullptr;
    HFONT bold_ = nullptr;
    std::vector<Item> items_;
    std::vector<std::pair<HWND, Scroller>> scrollers_;
};

// Background of the panels (the pages), set by the window's theme.
void setPanelBackground(COLORREF c);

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
