// Two-way bindings between controls and settings fields, shared by the settings
// pages (MainWindowPages.cpp, MainWindowGlobal.cpp). Internal to the settings window.
#pragma once

#include "ui/MainWindow.h"

#include <commctrl.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

namespace mm::ui {

// Page area inside the tab controls (design units).
inline constexpr int kPageX = 350, kPageY = 42, kPageW = 568, kPageH = 552;

inline std::wstring fmt(const wchar_t* f, double v) {
    wchar_t buf[64];
    swprintf(buf, 64, f, v);
    return buf;
}

// ---- generic binding helpers. `get` is a generic lambda returning a reference
// into the settings struct, e.g. [](auto& s) -> auto& { return s.name; }.

template <class T, class Get>
void bindText(BindingSet<T>& set, HWND e, Get get) {
    set.items.push_back({e, [=](const T& s) { setText(e, widen(get(s))); },
                         [=](T& s) { get(s) = narrow(getText(e)); }, nullptr});
}

template <class T, class Get>
void bindInt(BindingSet<T>& set, HWND e, Get get) {
    set.items.push_back({e, [=](const T& s) { setText(e, std::to_wstring(get(s))); },
                         [=](T& s) { get(s) = _wtoi(getText(e).c_str()); }, nullptr});
}

template <class T, class Get>
void bindCheck(BindingSet<T>& set, HWND c, Get get) {
    set.items.push_back({c, [=](const T& s) { setCheck(c, get(s) ? BST_CHECKED : BST_UNCHECKED); },
                         [=](T& s) { get(s) = getCheck(c) == BST_CHECKED; }, nullptr});
}

// Three-state check box: indeterminate = "use the Windows setting".
// The same option can appear on two pages, so refresh keeps every copy in sync.
template <class T, class Get>
void bindTri(BindingSet<T>& set, HWND c, Get get) {
    auto load = [=](const T& s) {
        const auto& v = get(s);
        setCheck(c, !v ? BST_INDETERMINATE : (*v ? BST_CHECKED : BST_UNCHECKED));
    };
    set.items.push_back({c, load,
                         [=](T& s) {
                             int st = getCheck(c);
                             if (st == BST_INDETERMINATE) get(s).reset();
                             else get(s) = st == BST_CHECKED;
                         },
                         load});
}

template <class T, class Get, class E>
void bindCombo(BindingSet<T>& set, HWND cb, Get get, std::vector<E> values) {
    set.items.push_back({cb,
                         [=](const T& s) {
                             for (size_t i = 0; i < values.size(); ++i) {
                                 if (values[i] == get(s)) comboSelect(cb, static_cast<int>(i));
                             }
                         },
                         [=](T& s) {
                             int i = comboSelected(cb);
                             if (i >= 0 && i < static_cast<int>(values.size())) get(s) = values[static_cast<size_t>(i)];
                         },
                         nullptr});
}

// Radio button that stands for one value of an enum field.
template <class T, class Get, class V>
void bindRadio(BindingSet<T>& set, HWND r, Get get, V value) {
    set.items.push_back({r, [=](const T& s) { setCheck(r, get(s) == value ? BST_CHECKED : BST_UNCHECKED); },
                         [=](T& s) {
                             if (getCheck(r) == BST_CHECKED) get(s) = value;
                         },
                         nullptr});
}

// Slider bound to a numeric field: slider position = value * scale.
template <class T, class Get>
void bindSlider(BindingSet<T>& set, HWND sl, HWND valueLabel, Get get, double scale,
                std::function<std::wstring(double)> format) {
    auto show = [=](double v) {
        if (valueLabel) setText(valueLabel, format(v));
    };
    set.items.push_back({sl,
                         [=](const T& s) {
                             double v = static_cast<double>(get(s));
                             sliderSet(sl, static_cast<int>(std::lround(v * scale)));
                             show(v);
                         },
                         [=](T& s) {
                             double v = sliderGet(sl) / scale;
                             using V = std::decay_t<decltype(get(s))>;
                             get(s) = static_cast<V>(std::is_integral_v<V> ? std::lround(v) : v);
                             show(v);
                         },
                         nullptr});
}

// "Override" check box + slider bound to std::optional<int>; when not overridden
// the slider shows the current Windows value and is disabled.
template <class T, class Get>
void bindOptSlider(BindingSet<T>& set, HWND chk, HWND sl, HWND valueLabel, Get get, std::function<int()> system,
                   std::function<std::wstring(int)> format) {
    auto load = [=](const T& s) {
        const auto& v = get(s);
        setCheck(chk, v ? BST_CHECKED : BST_UNCHECKED);
        int value = v ? *v : system();
        sliderSet(sl, value);
        setText(valueLabel, format(value) + (v ? L"" : L" (Windows)"));
        EnableWindow(sl, v.has_value());
    };
    auto store = [=](T& s) {
        if (getCheck(chk) == BST_CHECKED) get(s) = sliderGet(sl);
        else get(s).reset();
    };
    set.items.push_back({chk, load, store, nullptr});
    set.items.push_back({sl, nullptr, store, load});
}


}  // namespace mm::ui
