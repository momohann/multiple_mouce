#include "platform/AppTabs.h"

#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>

#include <cwctype>

#include "platform/Log.h"

namespace mm::app_tabs {

namespace {

// CLSID_CUIAutomation (declared by the SDK, but not every import library has it).
const CLSID kClsidCUIAutomation = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};

constexpr long kControlTypeProperty = 30003;   // UIA_ControlTypePropertyId
constexpr long kTabControlType = 50018;        // UIA_TabControlTypeId
constexpr long kTabItemControlType = 50019;    // UIA_TabItemControlTypeId
constexpr int kInvokePattern = 10000;          // UIA_InvokePatternId
constexpr int kSelectionItemPattern = 10010;   // UIA_SelectionItemPatternId
constexpr int kLegacyAccessiblePattern = 10018;  // UIA_LegacyIAccessiblePatternId

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring elementName(IUIAutomationElement* e) {
    BSTR b = nullptr;
    std::wstring name;
    if (SUCCEEDED(e->get_CurrentName(&b)) && b) {
        name.assign(b, SysStringLen(b));
        SysFreeString(b);
    }
    return name;
}

bool isSelected(IUIAutomationElement* e) {
    Com<IUIAutomationSelectionItemPattern> sel;
    BOOL selected = FALSE;
    if (SUCCEEDED(e->GetCurrentPatternAs(kSelectionItemPattern, __uuidof(IUIAutomationSelectionItemPattern),
                                         reinterpret_cast<void**>(sel.put()))) &&
        sel) {
        sel->get_CurrentIsSelected(&selected);
    }
    return selected != FALSE;
}

bool activate(IUIAutomationElement* e) {
    {
        Com<IUIAutomationSelectionItemPattern> sel;
        if (SUCCEEDED(e->GetCurrentPatternAs(kSelectionItemPattern, __uuidof(IUIAutomationSelectionItemPattern),
                                             reinterpret_cast<void**>(sel.put()))) &&
            sel && SUCCEEDED(sel->Select())) {
            return true;
        }
    }
    {
        Com<IUIAutomationInvokePattern> inv;
        if (SUCCEEDED(e->GetCurrentPatternAs(kInvokePattern, __uuidof(IUIAutomationInvokePattern),
                                             reinterpret_cast<void**>(inv.put()))) &&
            inv && SUCCEEDED(inv->Invoke())) {
            return true;
        }
    }
    Com<IUIAutomationLegacyIAccessiblePattern> acc;
    return SUCCEEDED(e->GetCurrentPatternAs(kLegacyAccessiblePattern, __uuidof(IUIAutomationLegacyIAccessiblePattern),
                                            reinterpret_cast<void**>(acc.put()))) &&
           acc && SUCCEEDED(acc->DoDefaultAction());
}

// Finds the tab items of a window. Only the first tab strip is used: it is found
// before the (potentially huge) page content in every common application.
bool findTabItems(HWND window, Com<IUIAutomation>& uia, Com<IUIAutomationElementArray>& items) {
    if (FAILED(CoCreateInstance(kClsidCUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation),
                                reinterpret_cast<void**>(uia.put()))) ||
        !uia) {
        return false;
    }
    {
        // Never wait long for an application that does not answer.
        Com<IUIAutomation2> uia2;
        if (SUCCEEDED(uia->QueryInterface(__uuidof(IUIAutomation2), reinterpret_cast<void**>(uia2.put()))) && uia2) {
            uia2->put_ConnectionTimeout(1000);
            uia2->put_TransactionTimeout(2000);
        }
    }
    Com<IUIAutomationElement> root;
    if (FAILED(uia->ElementFromHandle(window, root.put())) || !root) return false;

    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = kTabControlType;
    Com<IUIAutomationCondition> isTabStrip;
    if (FAILED(uia->CreatePropertyCondition(kControlTypeProperty, v, isTabStrip.put()))) return false;
    v.lVal = kTabItemControlType;
    Com<IUIAutomationCondition> isTabItem;
    if (FAILED(uia->CreatePropertyCondition(kControlTypeProperty, v, isTabItem.put()))) return false;

    Com<IUIAutomationElement> strip;
    if (FAILED(root->FindFirst(TreeScope_Descendants, isTabStrip.p, strip.put())) || !strip) return false;
    return SUCCEEDED(strip->FindAll(TreeScope_Descendants, isTabItem.p, items.put())) && items;
}

}  // namespace

bool listTabs(HWND window, std::vector<TabInfo>& out) {
    out.clear();
    Com<IUIAutomation> uia;
    Com<IUIAutomationElementArray> items;
    if (!findTabItems(window, uia, items)) return false;
    int n = 0;
    items->get_Length(&n);
    for (int i = 0; i < n && i < 200; ++i) {
        Com<IUIAutomationElement> e;
        if (FAILED(items->GetElement(i, e.put())) || !e) continue;
        TabInfo t;
        t.name = elementName(e.p);
        if (t.name.empty()) continue;
        t.selected = isSelected(e.p);
        out.push_back(std::move(t));
    }
    return !out.empty();
}

bool selectTab(HWND window, const std::wstring& nameContains) {
    Com<IUIAutomation> uia;
    Com<IUIAutomationElementArray> items;
    if (!findTabItems(window, uia, items)) return false;
    std::wstring needle = lower(nameContains);
    int n = 0;
    items->get_Length(&n);
    for (int i = 0; i < n && i < 200; ++i) {
        Com<IUIAutomationElement> e;
        if (FAILED(items->GetElement(i, e.put())) || !e) continue;
        if (lower(elementName(e.p)).find(needle) == std::wstring::npos) continue;
        if (isSelected(e.p)) return true;
        bool ok = activate(e.p);
        logf("tab select: %s", ok ? "ok" : "failed");
        return ok;
    }
    return false;
}

// ====================================================================== worker

ComWorker::~ComWorker() { stop(); }

void ComWorker::start() {
    if (thread_.joinable()) return;
    stop_ = false;
    thread_ = std::thread(&ComWorker::run, this);
}

void ComWorker::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        jobs_.clear();
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void ComWorker::post(std::function<void()> job) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) return;
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
}

size_t ComWorker::pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return jobs_.size();
}

void ComWorker::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
            if (stop_) break;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        job();
    }
    CoUninitialize();
}

}  // namespace mm::app_tabs
