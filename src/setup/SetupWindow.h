// The setup's window: a small wizard (install type and folder -> features and
// components -> progress -> finish). Modify starts at the features, update and
// uninstall go straight to the progress page.
#pragma once

#include <string>
#include <thread>
#include <vector>

#include "setup/Setup.h"
#include "ui/UiKit.h"

#include <commctrl.h>

namespace mm::setup {

enum class Mode { Install, Modify, Update, Uninstall };

class SetupWindow {
public:
    SetupWindow(Mode mode, Existing existing, Plan plan, bool removeSettings);
    ~SetupWindow();

    // Shows the window and runs until it closes. Returns the result (kCancelled when
    // the user left before anything changed).
    DWORD run();

private:
    enum Page { PageWelcome, PageFeatures, PageProgress, PageFinish, PageCount };

    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    bool create();
    void buildWelcome();
    void buildFeatures();
    void buildProgress();
    void buildFinish();
    void fillTree();
    void showPage(Page p);
    void updateHeader();
    void onNext();
    void onBack();
    bool confirmCancel();
    void browseFolder();
    void onScopeChanged();
    void startWork();
    void onWorkDone(DWORD result);
    void finish();

    // Tree of features and components.
    struct Node {
        HTREEITEM item;
        int kind;   // 0 feature, 1 component, 2 group
        int index;  // feature id / component index / group index
    };
    int stateOf(HTREEITEM item) const;  // 1 unchecked, 2 checked, 3 partly
    void setState(HTREEITEM item, int state);
    void onTreeItemChanged(HTREEITEM item, int newState);
    void syncGroups();
    void readTree();
    void selectDefaults(bool all);
    void showDescription(HTREEITEM item);
    const Node* nodeFor(HTREEITEM item) const;

    Mode mode_;
    Existing existing_;
    Plan plan_;
    bool removeSettings_;
    DWORD result_ = kCancelled;
    bool working_ = false;
    bool updatingTree_ = false;
    Page page_ = PageWelcome;

    HWND hwnd_ = nullptr;
    ui::Layout layout_;
    HFONT titleFont_ = nullptr;
    HWND title_ = nullptr, subtitle_ = nullptr;
    HWND pages_[PageCount] = {};
    HWND back_ = nullptr, next_ = nullptr, cancel_ = nullptr;
    // welcome
    HWND radioMachine_ = nullptr, radioUser_ = nullptr, dirEdit_ = nullptr, browse_ = nullptr;
    // features
    HWND tree_ = nullptr, description_ = nullptr, count_ = nullptr;
    std::vector<Node> nodes_;
    std::vector<ComponentInfo> components_;
    // progress / finish
    HWND status_ = nullptr, bar_ = nullptr, uacNote_ = nullptr;
    HWND resultText_ = nullptr, launch_ = nullptr, logNote_ = nullptr;

    std::thread worker_;
};

}  // namespace mm::setup
