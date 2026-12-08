// The help window: the help built into MultiMouse.exe (help/help-*.txt as resources),
// with a topic list, a search box and the text in a read-only rich edit box. Nothing
// is opened outside MultiMouse (no browser, no files).
#pragma once

#include <string>
#include <vector>

#include "core/HelpDoc.h"
#include "platform/Win.h"
#include "ui/UiKit.h"

namespace mm::ui {

// Resource ids of the help text (res/help.rc.in).
inline constexpr int kHelpResourceJa = 301;
inline constexpr int kHelpResourceEn = 302;

class HelpWindow {
public:
    HelpWindow() = default;
    ~HelpWindow();
    HelpWindow(const HelpWindow&) = delete;
    HelpWindow& operator=(const HelpWindow&) = delete;

    // Opens (or brings up) the window at `topicId`, scrolled to `heading` when given.
    // `scale` is the size setting of the settings window (percent).
    void show(HWND owner, const std::string& topicId = {}, const std::wstring& heading = {}, int scale = 100);
    void close();
    bool isOpen() const { return hwnd_ != nullptr; }
    bool preTranslate(MSG* msg);
    void applyTheme();
    // A process of its own ("MultiMouse.exe --help-window"): closing it ends the
    // message loop.
    void setStandalone(bool on) { standalone_ = on; }

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void build();
    void place();
    void fillList();
    void showTopic(int index, const std::wstring& heading);
    void scrollToText(const std::wstring& text, bool select);
    int indexOf(const std::string& id) const;

    HWND hwnd_ = nullptr;
    HWND search_ = nullptr;
    HWND list_ = nullptr;
    HWND text_ = nullptr;
    Layout layout_;
    std::vector<HelpTopic> topics_;
    std::vector<int> shown_;  // topic index of each list row
    int current_ = -1;
    int scale_ = 100;
    bool standalone_ = false;
};

// The help text of the current language from the resources ("" when missing).
std::string loadHelpText();

}  // namespace mm::ui
