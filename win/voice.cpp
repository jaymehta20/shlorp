// For people who listen instead of look: Narrator says what is selected and what happened.
#include "win.h"
#include <uiautomation.h>

struct Voice : IRawElementProviderSimple {
  ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
    if (id == __uuidof(IUnknown) || id == __uuidof(IRawElementProviderSimple)) {
      *out = this;
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions *o) override {
    *o = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown **o) override {
    *o = nullptr;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT *v) override {
    VariantInit(v);
    if (id == UIA_NamePropertyId) {
      v->vt = VT_BSTR;
      v->bstrVal = SysAllocString(L"Shlorp");
    }
    if (id == UIA_ControlTypePropertyId) {
      v->vt = VT_I4;
      v->lVal = UIA_ListControlTypeId;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple **o) override {
    return UiaHostProviderFromHwnd(window, o);
  }
};
static Voice voice;
void speak(const Bytes &s) {
  if (!UiaClientsAreListening()) return;
  BSTR t = SysAllocString(wide(s).c_str()), id = SysAllocString(L"shlorp");
  UiaRaiseNotificationEvent(&voice, NotificationKind_ItemAdded,
                            NotificationProcessing_ImportantMostRecent, t, id);
  SysFreeString(t);
  SysFreeString(id);
}
LRESULT describeWindow(WPARAM wp, LPARAM lp) {
  if (LONG(lp) != UiaRootObjectId) return DefWindowProcW(window, WM_GETOBJECT, wp, lp);
  return UiaReturnRawElementProvider(window, wp, lp, &voice);
}
