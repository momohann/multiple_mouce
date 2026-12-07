#include "platform/ShellOpen.h"

// The COM base headers first: with WIN32_LEAN_AND_MEAN, windows.h leaves them out and
// the Windows SDK's exdisp.h / shldisp.h need them ("interface", IDispatch).
#include <objbase.h>
#include <ole2.h>
// shellapi.h before shldisp.h: both see ShellExecute as the same macro.
#include <shellapi.h>

#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "platform/Log.h"

namespace mm {

namespace {

// Balanced CoInitializeEx / CoUninitialize. A thread that already has COM in another
// apartment mode gets RPC_E_CHANGED_MODE and still may use it, without uninitializing.
struct ComScope {
    bool ok;
    ComScope() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {}
    ~ComScope() {
        if (ok) CoUninitialize();
    }
};

}  // namespace

bool shellExecuteAsUser(const std::wstring& file, const std::wstring& args, const std::wstring& dir) {
    ComScope com;
    bool ok = false;
    IShellWindows* windows = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_IShellWindows,
                                reinterpret_cast<void**>(&windows)))) {
        return false;
    }
    VARIANT empty;
    VariantInit(&empty);
    long hwnd = 0;
    IDispatch* desktop = nullptr;
    if (SUCCEEDED(windows->FindWindowSW(&empty, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desktop)) && desktop) {
        IServiceProvider* sp = nullptr;
        IShellBrowser* browser = nullptr;
        IShellView* view = nullptr;
        IDispatch* background = nullptr;
        IShellFolderViewDual* folderView = nullptr;
        IDispatch* app = nullptr;
        IShellDispatch2* shell = nullptr;
        if (SUCCEEDED(desktop->QueryInterface(IID_IServiceProvider, reinterpret_cast<void**>(&sp))) &&
            SUCCEEDED(sp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void**>(&browser))) &&
            SUCCEEDED(browser->QueryActiveShellView(&view)) &&
            SUCCEEDED(view->GetItemObject(SVGIO_BACKGROUND, IID_IDispatch, reinterpret_cast<void**>(&background))) &&
            SUCCEEDED(background->QueryInterface(IID_IShellFolderViewDual, reinterpret_cast<void**>(&folderView))) &&
            SUCCEEDED(folderView->get_Application(&app)) &&
            SUCCEEDED(app->QueryInterface(IID_IShellDispatch2, reinterpret_cast<void**>(&shell)))) {
            BSTR bFile = SysAllocString(file.c_str());
            VARIANT vArgs, vDir, vOp, vShow;
            VariantInit(&vArgs);
            VariantInit(&vDir);
            VariantInit(&vOp);
            VariantInit(&vShow);
            vArgs.vt = VT_BSTR;
            vArgs.bstrVal = SysAllocString(args.c_str());
            vDir.vt = VT_BSTR;
            vDir.bstrVal = SysAllocString(dir.c_str());
            vOp.vt = VT_BSTR;
            vOp.bstrVal = SysAllocString(L"open");
            vShow.vt = VT_I4;
            vShow.lVal = SW_SHOWNORMAL;
            ok = SUCCEEDED(shell->ShellExecute(bFile, vArgs, vDir, vOp, vShow));
            SysFreeString(bFile);
            VariantClear(&vArgs);
            VariantClear(&vDir);
            VariantClear(&vOp);
        }
        if (shell) shell->Release();
        if (app) app->Release();
        if (folderView) folderView->Release();
        if (background) background->Release();
        if (view) view->Release();
        if (browser) browser->Release();
        if (sp) sp->Release();
        desktop->Release();
    }
    windows->Release();
    return ok;
}

bool shellOpen(HWND owner, const std::wstring& file, const std::wstring& args) {
    if (file.empty()) return false;
    if (isProcessElevated() || hasUiAccess()) {
        // Never opened directly from here: the browser or the program would get these rights.
        // The caller shows the path instead.
        if (shellExecuteAsUser(file, args, std::wstring())) return true;
        logf("shell: could not open through Explorer; not opening it with this program's rights");
        return false;
    }
    HINSTANCE r = ShellExecuteW(owner, L"open", file.c_str(), args.empty() ? nullptr : args.c_str(), nullptr,
                                SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(r) > 32;
}

}  // namespace mm
