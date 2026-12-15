#include "DockAccessible.h"
#include <oleacc.h>
#include <wrl/implements.h>

namespace dock {
namespace {
using namespace Microsoft::WRL;

HRESULT number(VARIANT* out, LONG n) {
    if (!out) return E_POINTER;
    VariantInit(out);
    out->vt = VT_I4;
    out->lVal = n;
    return S_OK;
}

HRESULT text(BSTR* out, const wchar_t* value = nullptr) {
    if (!out) return E_POINTER;
    *out = value ? SysAllocString(value) : nullptr;
    if (!value) return S_FALSE;
    return *out ? S_OK : E_OUTOFMEMORY;
}

// A toolbar with MSAA simple children (1-based IDs). No references to App,
// its live vector or the COM clients survive across calls into the host.
class Toolbar final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IAccessible> {
    HWND window;
    std::vector<AccessibleItem> items;
    UINT_PTR generation;
    RECT initial{};

    LONG count() const { return LONG(items.size()); }
    bool valid(const VARIANT& v) const {
        return v.vt == VT_I4 && v.lVal >= CHILDID_SELF && v.lVal <= count();
    }

    RECT bounds(LONG id, RECT current) const {
        if (id == CHILDID_SELF) return current;
        auto r = items[id - 1].screen;
        OffsetRect(&r, current.left - initial.left, current.top - initial.top);
        return r;
    }

public:
    Toolbar(HWND hwnd, const std::vector<AccessibleItem>& entries, UINT_PTR version)
        : window(hwnd), items(entries), generation(version) {
        GetWindowRect(window, &initial);
    }

    // Use the system's MSAA type information for late-bound automation.
    STDMETHOD(GetTypeInfoCount)(UINT* n) override {
        if (!n) return E_POINTER;
        *n = 1;
        return S_OK;
    }
    STDMETHOD(GetTypeInfo)(UINT i, LCID locale, ITypeInfo** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (i) return DISP_E_BADINDEX;
        ComPtr<ITypeLib> library;
        HRESULT hr = LoadRegTypeLib(LIBID_Accessibility, 1, 1, locale, &library);
        return FAILED(hr) ? hr : library->GetTypeInfoOfGuid(IID_IAccessible, out);
    }
    STDMETHOD(GetIDsOfNames)(REFIID, LPOLESTR* names, UINT n, LCID locale, DISPID* ids) override {
        ComPtr<ITypeInfo> info;
        HRESULT hr = GetTypeInfo(0, locale, &info);
        return FAILED(hr) ? hr : DispGetIDsOfNames(info.Get(), names, n, ids);
    }
    STDMETHOD(Invoke)(DISPID id, REFIID, LCID locale, WORD flags, DISPPARAMS* args,
                      VARIANT* result, EXCEPINFO* error, UINT* badArg) override {
        ComPtr<ITypeInfo> info;
        HRESULT hr = GetTypeInfo(0, locale, &info);
        if (FAILED(hr)) return hr;
        return DispInvoke(static_cast<IAccessible*>(this), info.Get(), id, flags,
                          args, result, error, badArg);
    }

    STDMETHOD(get_accParent)(IDispatch** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return AccessibleObjectFromWindow(window, OBJID_WINDOW, IID_PPV_ARGS(out));
    }
    STDMETHOD(get_accChildCount)(LONG* n) override {
        if (!n) return E_POINTER;
        *n = count();
        return S_OK;
    }
    STDMETHOD(get_accChild)(VARIANT v, IDispatch** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return valid(v) && v.lVal ? S_FALSE : E_INVALIDARG;
    }
    STDMETHOD(get_accName)(VARIANT v, BSTR* out) override {
        if (!valid(v)) return E_INVALIDARG;
        return text(out, v.lVal ? items[v.lVal - 1].label.c_str() : L"LumaTiles");
    }
    STDMETHOD(get_accRole)(VARIANT v, VARIANT* out) override {
        if (!valid(v)) return E_INVALIDARG;
        return number(out, v.lVal ? ROLE_SYSTEM_PUSHBUTTON : ROLE_SYSTEM_TOOLBAR);
    }
    STDMETHOD(get_accState)(VARIANT v, VARIANT* out) override {
        if (!valid(v)) return E_INVALIDARG;
        LONG state = 0;
        if (v.lVal) {
            state = STATE_SYSTEM_FOCUSABLE;
            if (items[v.lVal - 1].focused) state |= STATE_SYSTEM_FOCUSED;
        }
        if (!IsWindowVisible(window)) state |= STATE_SYSTEM_INVISIBLE;
        if (!IsWindowEnabled(window)) state |= STATE_SYSTEM_UNAVAILABLE;
        return number(out, state);
    }
    STDMETHOD(get_accFocus)(VARIANT* out) override {
        if (!out) return E_POINTER;
        for (LONG i = 0; i < count(); ++i)
            if (items[i].focused) return number(out, i + 1);
        VariantInit(out);
        return S_FALSE;
    }
    STDMETHOD(get_accDefaultAction)(VARIANT v, BSTR* out) override {
        if (!valid(v)) return E_INVALIDARG;
        return text(out, v.lVal ? L"按下" : nullptr);
    }
    STDMETHOD(accDoDefaultAction)(VARIANT v) override {
        if (!valid(v) || !v.lVal) return E_INVALIDARG;
        if (!IsWindowEnabled(window) || !IsWindowVisible(window)) return S_FALSE;
        return PostMessageW(window, accessibleAction, WPARAM(v.lVal - 1), LPARAM(generation))
                   ? S_OK : E_FAIL;
    }

    STDMETHOD(accLocation)(LONG* x, LONG* y, LONG* w, LONG* h, VARIANT v) override {
        if (!x || !y || !w || !h) return E_POINTER;
        if (!valid(v)) return E_INVALIDARG;
        RECT current{};
        if (!GetWindowRect(window, &current)) return E_FAIL;
        const RECT r = bounds(v.lVal, current);
        *x = r.left;
        *y = r.top;
        *w = r.right - r.left;
        *h = r.bottom - r.top;
        return S_OK;
    }
    STDMETHOD(accHitTest)(LONG x, LONG y, VARIANT* out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        RECT current{};
        if (!GetWindowRect(window, &current) || !PtInRect(&current, {x, y})) return S_FALSE;
        for (LONG i = 1; i <= count(); ++i) {
            const RECT r = bounds(i, current);
            if (PtInRect(&r, {x, y})) return number(out, i);
        }
        return number(out, CHILDID_SELF);
    }
    STDMETHOD(accNavigate)(LONG dir, VARIANT v, VARIANT* out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        if (!valid(v)) return E_INVALIDARG;
        LONG id = v.lVal;
        if (!id && dir == NAVDIR_FIRSTCHILD) id = 1;
        else if (!id && dir == NAVDIR_LASTCHILD) id = count();
        else if (id && (dir == NAVDIR_NEXT || dir == NAVDIR_RIGHT)) ++id;
        else if (id && (dir == NAVDIR_PREVIOUS || dir == NAVDIR_LEFT)) --id;
        else return S_FALSE;
        return id > 0 && id <= count() ? number(out, id) : S_FALSE;
    }

    STDMETHOD(get_accSelection)(VARIANT* out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        return S_FALSE;
    }
    STDMETHOD(get_accValue)(VARIANT, BSTR* out) override { return text(out); }
    STDMETHOD(get_accDescription)(VARIANT, BSTR* out) override { return text(out); }
    STDMETHOD(get_accHelp)(VARIANT, BSTR* out) override { return text(out); }
    STDMETHOD(get_accHelpTopic)(BSTR* out, VARIANT, LONG* topic) override {
        if (!topic) return E_POINTER;
        *topic = 0;
        return text(out);
    }
    STDMETHOD(get_accKeyboardShortcut)(VARIANT, BSTR* out) override { return text(out); }
    STDMETHOD(accSelect)(LONG, VARIANT) override { return DISP_E_MEMBERNOTFOUND; }
    STDMETHOD(put_accName)(VARIANT, BSTR) override { return DISP_E_MEMBERNOTFOUND; }
    STDMETHOD(put_accValue)(VARIANT, BSTR) override { return DISP_E_MEMBERNOTFOUND; }
};
} // namespace

LRESULT accessible(HWND window, WPARAM wp, LPARAM lp,
                   const std::vector<AccessibleItem>& items, UINT_PTR generation) {
    if (LONG(lp) != OBJID_CLIENT) return DefWindowProcW(window, WM_GETOBJECT, wp, lp);
    auto toolbar = Make<Toolbar>(window, items, generation);
    return toolbar ? LresultFromObject(IID_IAccessible, wp, toolbar.Get()) : 0;
}

} // namespace dock
