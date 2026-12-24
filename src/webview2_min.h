#pragma once

// Minimal binary-stable COM interface declarations for Microsoft Edge WebView2.
// Verified against official Microsoft.Web.WebView2 1.0.2903.40 WebView2.h.
// Zero external DLLs or SDK headers required: loads EmbeddedBrowserWebView.dll
// on-demand from the installed Windows Edge WebView2 Runtime.

#include <objidl.h>
#include <unknwn.h>
#include <windows.h>

struct EventRegistrationToken {
    int64_t value;
};

enum COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT : int {
    COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG = 0,
    COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_JPEG = 1,
};

enum COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND : int {
    COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY = 0,
    COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW = 1,
    COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS = 2,
};

enum COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL : int {
    COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL = 0,
    COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW = 1,
};

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Environment;
struct ICoreWebView2Settings;
struct ICoreWebView2NavigationCompletedEventArgs;

// {2fde08a8-1e9a-4766-8c05-95a9ceb9d1c5}
static constexpr GUID IID_ICoreWebView2EnvironmentOptions = {
    0x2fde08a8, 0x1e9a, 0x4766, {0x8c, 0x05, 0x95, 0xa9, 0xce, 0xb9, 0xd1, 0xc5}};

// {b96d755e-0319-4e92-a296-23436f46a1fc}
static constexpr GUID IID_ICoreWebView2Environment = {
    0xb96d755e, 0x0319, 0x4e92, {0xa2, 0x96, 0x23, 0x43, 0x6f, 0x46, 0xa1, 0xfc}};

// {4d00c0d1-9434-4eb6-8078-8697a560334f}
static constexpr GUID IID_ICoreWebView2Controller = {
    0x4d00c0d1, 0x9434, 0x4eb6, {0x80, 0x78, 0x86, 0x97, 0xa5, 0x60, 0x33, 0x4f}};

// {76eceacb-0462-4d94-ac83-423a6793775e}
static constexpr GUID IID_ICoreWebView2 = {
    0x76eceacb, 0x0462, 0x4d94, {0xac, 0x83, 0x42, 0x3a, 0x67, 0x93, 0x77, 0x5e}};

// {A0D6DF20-3B92-416D-AA0C-437A9C727857}
static constexpr GUID IID_ICoreWebView2_3 = {
    0xa0d6df20, 0x3b92, 0x416d, {0xaa, 0x0c, 0x43, 0x7a, 0x9c, 0x72, 0x78, 0x57}};

// {E9632730-6E1E-43AB-B7B8-7B2C9E62E094}
static constexpr GUID IID_ICoreWebView2_8 = {
    0xe9632730, 0x6e1e, 0x43ab, {0xb7, 0xb8, 0x7b, 0x2c, 0x9e, 0x62, 0xe0, 0x94}};

// {6921f954-79b0-437f-a997-c85811897c68}
static constexpr GUID IID_ICoreWebView2_19 = {
    0x6921f954, 0x79b0, 0x437f, {0xa9, 0x97, 0xc8, 0x58, 0x11, 0x89, 0x7c, 0x68}};

// {e562e4f0-d7fa-43ac-8d71-c05150499f00}
static constexpr GUID IID_ICoreWebView2Settings = {
    0xe562e4f0, 0xd7fa, 0x43ac, {0x8d, 0x71, 0xc0, 0x51, 0x50, 0x49, 0x9f, 0x00}};

// {4e8a3389-c9d8-4bd2-b6b5-124fee6cc14d}
static constexpr GUID IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler = {
    0x4e8a3389, 0xc9d8, 0x4bd2, {0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d}};

// {6c4819f3-c9b7-4260-8127-c9f5bde7f68c}
static constexpr GUID IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler = {
    0x6c4819f3, 0xc9b7, 0x4260, {0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c}};

// {d33a35bf-1c49-4f98-93ab-006e0533fe1c}
static constexpr GUID IID_ICoreWebView2NavigationCompletedEventHandler = {
    0xd33a35bf, 0x1c49, 0x4f98, {0x93, 0xab, 0x00, 0x6e, 0x05, 0x33, 0xfe, 0x1c}};

// {00f206a7-9d17-4605-91f6-4e8e4de192e3}
static constexpr GUID IID_ICoreWebView2TrySuspendCompletedHandler = {
    0x00f206a7, 0x9d17, 0x4605, {0x91, 0xf6, 0x4e, 0x8e, 0x4d, 0xe1, 0x92, 0xe3}};

// {697e05e9-3d8f-45fa-96f4-8ffe1ededaf5}
static constexpr GUID IID_ICoreWebView2CapturePreviewCompletedHandler = {
    0x697e05e9, 0x3d8f, 0x45fa, {0x96, 0xf4, 0x8f, 0xfe, 0x1e, 0xde, 0xda, 0xf5}};

struct ICoreWebView2EnvironmentOptions : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL allow) = 0;
};

struct ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Environment* createdEnvironment) = 0;
};

struct ICoreWebView2CreateCoreWebView2ControllerCompletedHandler : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Controller* createdController) = 0;
};

struct ICoreWebView2NavigationCompletedEventHandler : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args) = 0;
};

struct ICoreWebView2TrySuspendCompletedHandler : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, BOOL isSuccessful) = 0;
};

struct ICoreWebView2CapturePreviewCompletedHandler : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode) = 0;
};

struct ICoreWebView2Environment : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateCoreWebView2Controller(
        HWND parentWindow,
        ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateWebResourceResponse(
        IStream*, int, LPCWSTR, LPCWSTR, IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_BrowserVersionString(LPWSTR* versionInfo) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_NewBrowserVersionAvailable(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_NewBrowserVersionAvailable(EventRegistrationToken) = 0;
};

struct ICoreWebView2Controller : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_IsVisible(BOOL* isVisible) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsVisible(BOOL isVisible) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Bounds(RECT* bounds) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Bounds(RECT bounds) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ZoomFactor(double* zoomFactor) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ZoomFactor(double zoomFactor) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ZoomFactorChanged(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ZoomFactorChanged(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBoundsAndZoomFactor(RECT bounds, double zoomFactor) = 0;
    virtual HRESULT STDMETHODCALLTYPE MoveFocus(int reason) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_MoveFocusRequested(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_MoveFocusRequested(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_GotFocus(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_GotFocus(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_LostFocus(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_LostFocus(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_AcceleratorKeyPressed(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_AcceleratorKeyPressed(EventRegistrationToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ParentWindow(HWND* parentWindow) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ParentWindow(HWND parentWindow) = 0;
    virtual HRESULT STDMETHODCALLTYPE NotifyParentWindowPositionChanged(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE Close(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CoreWebView2(ICoreWebView2** coreWebView2) = 0;
};

struct ICoreWebView2Settings : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_IsScriptEnabled(BOOL* isScriptEnabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsScriptEnabled(BOOL isScriptEnabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsWebMessageEnabled(BOOL* isWebMessageEnabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsWebMessageEnabled(BOOL isWebMessageEnabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AreDefaultScriptDialogsEnabled(BOOL* enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AreDefaultScriptDialogsEnabled(BOOL enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsStatusBarEnabled(BOOL* enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsStatusBarEnabled(BOOL enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AreDevToolsEnabled(BOOL* enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AreDevToolsEnabled(BOOL enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AreDefaultContextMenusEnabled(BOOL* enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AreDefaultContextMenusEnabled(BOOL enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AreHostObjectsAllowed(BOOL* allowed) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AreHostObjectsAllowed(BOOL allowed) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsZoomControlEnabled(BOOL* enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsZoomControlEnabled(BOOL enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsBuiltInErrorPageEnabled(BOOL* enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsBuiltInErrorPageEnabled(BOOL enabled) = 0;
};

struct ICoreWebView2 : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_Settings(ICoreWebView2Settings** settings) = 0;                  // +0
    virtual HRESULT STDMETHODCALLTYPE get_Source(LPWSTR* uri) = 0;                                         // +1
    virtual HRESULT STDMETHODCALLTYPE Navigate(LPCWSTR uri) = 0;                                           // +2
    virtual HRESULT STDMETHODCALLTYPE NavigateToString(LPCWSTR htmlContent) = 0;                           // +3
    virtual HRESULT STDMETHODCALLTYPE add_NavigationStarting(IUnknown*, EventRegistrationToken*) = 0;      // +4
    virtual HRESULT STDMETHODCALLTYPE remove_NavigationStarting(EventRegistrationToken) = 0;               // +5
    virtual HRESULT STDMETHODCALLTYPE add_ContentLoading(IUnknown*, EventRegistrationToken*) = 0;          // +6
    virtual HRESULT STDMETHODCALLTYPE remove_ContentLoading(EventRegistrationToken) = 0;                   // +7
    virtual HRESULT STDMETHODCALLTYPE add_SourceChanged(IUnknown*, EventRegistrationToken*) = 0;           // +8
    virtual HRESULT STDMETHODCALLTYPE remove_SourceChanged(EventRegistrationToken) = 0;                    // +9
    virtual HRESULT STDMETHODCALLTYPE add_HistoryChanged(IUnknown*, EventRegistrationToken*) = 0;          // +10
    virtual HRESULT STDMETHODCALLTYPE remove_HistoryChanged(EventRegistrationToken) = 0;                   // +11
    virtual HRESULT STDMETHODCALLTYPE add_NavigationCompleted(
        ICoreWebView2NavigationCompletedEventHandler* eventHandler, EventRegistrationToken* token) = 0;    // +12
    virtual HRESULT STDMETHODCALLTYPE remove_NavigationCompleted(EventRegistrationToken token) = 0;        // +13
    virtual HRESULT STDMETHODCALLTYPE _slot14() = 0;  // add_FrameNavigationStarting
    virtual HRESULT STDMETHODCALLTYPE _slot15() = 0;  // remove_FrameNavigationStarting
    virtual HRESULT STDMETHODCALLTYPE _slot16() = 0;  // add_FrameNavigationCompleted
    virtual HRESULT STDMETHODCALLTYPE _slot17() = 0;  // remove_FrameNavigationCompleted
    virtual HRESULT STDMETHODCALLTYPE _slot18() = 0;  // add_ScriptDialogOpening
    virtual HRESULT STDMETHODCALLTYPE _slot19() = 0;  // remove_ScriptDialogOpening
    virtual HRESULT STDMETHODCALLTYPE _slot20() = 0;  // add_PermissionRequested
    virtual HRESULT STDMETHODCALLTYPE _slot21() = 0;  // remove_PermissionRequested
    virtual HRESULT STDMETHODCALLTYPE _slot22() = 0;  // add_ProcessFailed
    virtual HRESULT STDMETHODCALLTYPE _slot23() = 0;  // remove_ProcessFailed
    virtual HRESULT STDMETHODCALLTYPE AddScriptToExecuteOnDocumentCreated(LPCWSTR javaScript, IUnknown* handler) = 0; // +24
    virtual HRESULT STDMETHODCALLTYPE _slot25() = 0;  // RemoveScriptToExecuteOnDocumentCreated
    virtual HRESULT STDMETHODCALLTYPE ExecuteScript(LPCWSTR javaScript, IUnknown* handler) = 0;            // +26
    virtual HRESULT STDMETHODCALLTYPE CapturePreview(
        COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT imageFormat,
        IStream* imageStream,
        ICoreWebView2CapturePreviewCompletedHandler* handler) = 0;                                         // +27
    virtual HRESULT STDMETHODCALLTYPE Reload(void) = 0;                                                    // +28
    virtual HRESULT STDMETHODCALLTYPE _slot29() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot30() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot31() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot32() = 0;
    virtual HRESULT STDMETHODCALLTYPE CallDevToolsProtocolMethod(
        LPCWSTR methodName, LPCWSTR parametersAsJson, IUnknown* handler) = 0;                             // +33
    virtual HRESULT STDMETHODCALLTYPE get_BrowserProcessId(UINT32* value) = 0;                             // +34
    virtual HRESULT STDMETHODCALLTYPE _slot35() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot36() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot37() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot38() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot39() = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop(void) = 0;                                                      // +40
    virtual HRESULT STDMETHODCALLTYPE _slot41() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot42() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot43() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot44() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot45() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot46() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot47() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot48() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot49() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot50() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot51() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot52() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot53() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot54() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot55() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot56() = 0;
    virtual HRESULT STDMETHODCALLTYPE _slot57() = 0;
};

struct ICoreWebView2_2 : public ICoreWebView2 {
    virtual HRESULT STDMETHODCALLTYPE _s2_0() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s2_1() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s2_2() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s2_3() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s2_4() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s2_5() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s2_6() = 0;
};

struct ICoreWebView2_3 : public ICoreWebView2_2 {
    virtual HRESULT STDMETHODCALLTYPE TrySuspend(ICoreWebView2TrySuspendCompletedHandler* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE Resume(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsSuspended(BOOL* isSuspended) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVirtualHostNameToFolderMapping(LPCWSTR, LPCWSTR, int) = 0;
    virtual HRESULT STDMETHODCALLTYPE ClearVirtualHostNameToFolderMapping(LPCWSTR) = 0;
};

struct ICoreWebView2_4 : public ICoreWebView2_3 {
    virtual HRESULT STDMETHODCALLTYPE _s4_0() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s4_1() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s4_2() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s4_3() = 0;
};

struct ICoreWebView2_5 : public ICoreWebView2_4 {
    virtual HRESULT STDMETHODCALLTYPE _s5_0() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s5_1() = 0;
};

struct ICoreWebView2_6 : public ICoreWebView2_5 {
    virtual HRESULT STDMETHODCALLTYPE _s6_0() = 0;
};

struct ICoreWebView2_7 : public ICoreWebView2_6 {
    virtual HRESULT STDMETHODCALLTYPE _s7_0() = 0;
};

struct ICoreWebView2_8 : public ICoreWebView2_7 {
    virtual HRESULT STDMETHODCALLTYPE _s8_0() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s8_1() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsMuted(BOOL* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsMuted(BOOL value) = 0;
    virtual HRESULT STDMETHODCALLTYPE _s8_4() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s8_5() = 0;
    virtual HRESULT STDMETHODCALLTYPE _s8_6() = 0;
};

// Padding for ICoreWebView2_9 (9) + _10 (2) + _11 (3) + _12 (3) + _13 (1)
// + _14 (3) + _15 (4) + _16 (3) + _17 (1) + _18 (2) = 31 slots
struct ICoreWebView2_18_Pad : public ICoreWebView2_8 {
    virtual HRESULT STDMETHODCALLTYPE _p00() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p01() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p02() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p03() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p04() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p05() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p06() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p07() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p08() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p09() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p10() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p11() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p12() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p13() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p14() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p15() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p16() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p17() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p18() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p19() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p20() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p21() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p22() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p23() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p24() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p25() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p26() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p27() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p28() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p29() = 0;
    virtual HRESULT STDMETHODCALLTYPE _p30() = 0;
};

struct ICoreWebView2_19 : public ICoreWebView2_18_Pad {
    virtual HRESULT STDMETHODCALLTYPE get_MemoryUsageTargetLevel(
        COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL* level) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MemoryUsageTargetLevel(
        COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL level) = 0;
};

