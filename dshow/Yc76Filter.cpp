/**
 * Yc76Filter.cpp - DirectShow Source Filter implementation
 *
 * This is the DirectShow filter that exposes the Intel YC76 camera
 * as a standard Windows webcam device.
 *
 * USB streaming is driven through the base class worker thread:
 *   OnThreadCreate()  - find/initialize device, start isoc stream, register frame callback
 *   OnThreadDestroy() - stop isoc stream, close device
 *
 * The libusb worker thread invokes the frame callback; the callback
 * converts the frame and stores it under a mutex; the base class worker
 * thread copies it into a media sample in FillBuffer().
 *
 * Register: regsvr32 yc76filter.dll
 * Unregister: regsvr32 /u yc76filter.dll
 */

#include <windows.h>
#include <new>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <streams.h>
#include <ds99.h>
#include <initguid.h>
#include <dvdmedia.h>
#include "Yc76Guids.h"
#include "Yc76Filter.h"
#include "dllsetup.h"      /* AMovieDllRegisterServer2 */

/* ========================================================================
 * Activation Diagnostics (2026-11-23)
 *
 * The 1996 combase fails YC76 activations with E_FAIL in some processes
 * (graph_test: after an fgproxy graph activation in the same process)
 * while byte-identical probes in fresh processes succeed (yprobe3/4).
 * These log lines pinpoint which stage of the activation dies in the
 * failing process. Temporary: strip before shipping.
 * ======================================================================== */
/* Hardened 2026-12-10: the old fopen/vfprintf logger carried no
 * pid/timestamp (sessions could not be attributed across processes or
 * correlated with fgproxy.log) and had no retry - a tailing viewer or
 * AV scan holding the file silently dropped lines (the same loss
 * fgproxy documents). Now mirrors fgproxy's Log(): one vsnprintf into
 * a stack buffer, ONE WriteFile under FILE_APPEND_DATA (the OS appends
 * atomically per write), FlushFileBuffers so lines survive a hang/kill
 * of the process, 6 open attempts with growing backoff (~620 ms worst
 * case). DllMain-safe: CreateFileW/WriteFile/GetLocalTime/Sleep do not
 * load DLLs and never take the loader lock, so calling this from
 * DllMain under the loader lock stays legal. */
static void Yc76Log(const char *fmt, ...)
{
    char buf[2048];
    int n;
    SYSTEMTIME st;
    va_list ap;

    GetLocalTime(&st);
    n = _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        "[yc76 %02u:%02u:%02u.%03u pid=%lu tid=%lu] ",
        (unsigned)st.wHour, (unsigned)st.wMinute,
        (unsigned)st.wSecond, (unsigned)st.wMilliseconds,
        (unsigned long)GetCurrentProcessId(),
        (unsigned long)GetCurrentThreadId());
    if (n < 0)
        return;
    va_start(ap, fmt);
    n += _vsnprintf_s(buf + n, sizeof(buf) - n, _TRUNCATE, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    /* Callers pass messages WITHOUT a trailing newline (unlike fgproxy,
     * whose callers embed \n); the old logger added one via fputc. Match
     * that so each call lands on its own line. */
    if (n < (int)sizeof(buf) - 1)
        buf[n++] = '\n';

    HANDLE h = INVALID_HANDLE_VALUE;
    int attempt;
    static const int backoff_ms[] = { 5, 15, 50, 150, 400 };
    for (attempt = 0; attempt < 6; attempt++) {
        h = CreateFileW(
            L"C:\\Users\\hesa\\AppData\\Local\\Temp\\opencode\\yc76.log",
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE)
            break;
        if (attempt < 5)
            Sleep(backoff_ms[attempt]);
    }
    if (h == INVALID_HANDLE_VALUE)
        return; /* still blind on this line, but rare */
    DWORD written = 0;
    WriteFile(h, buf, (DWORD)n, &written, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
}

static void Yc76LogGuid(const char *tag, const GUID &g)
{
    const BYTE *p = (const BYTE *)&g;
    char s[64] = {0};
    int off = 0;
    for (int i = 0; i < 16 && off < 60; i++)
        off += sprintf(s + off, "%02x ", p[i]);
    Yc76Log("%s %s", tag, s);
}

/* Log a GUID reached through a caller pointer (2026 KS calls pass
 * REFGUID as a pointer in RDX). Only reads 16 bytes after a basic
 * validity check; never writes. */
static void Yc76LogGuidPtr(const char *tag, const void *p)
{
    if ((SIZE_T)p < 0x10000) { Yc76Log("%s <bad ptr %p>\n", tag, p); return; }
    const GUID *g = (const GUID *)p;
    Yc76LogGuid(tag, *g);
    Yc76Log("\n");
}

/* Compare a REFIID against literal GUID fields.
 *
 * The QI code must NOT use a named GUID COMDAT (`riid == IID_...`) for
 * the proc-amp entry: with the 26100 toolchain the /GL (LTCG) linker
 * re-assigns this COMDAT's .rdata slot to a function-pointer table, so
 * the compiled comparison loads two vtable pointers instead of the GUID
 * (observed 2026-11-25: QI with C6E13370 returned E_NOINTERFACE while
 * probe and filter logged byte-identical GUIDs; disassembly of the
 * built DLL showed the comparison reading 0x18000xxxx pointers).
 * Comparing field-by-field against literals embeds the bytes in the
 * code itself, so the match no longer depends on where the linker
 * decides to place (or drop) the COMDAT. */

/* ========================================================================
 * Filter Registration Tables
 * ======================================================================== */

/* Media types supported (subtype set dynamically) */
const AMOVIESETUP_MEDIATYPE sudOpPinTypes = {
    &MEDIATYPE_Video,       /* Major type */
    &MEDIASUBTYPE_NULL      /* Sub type (will be set dynamically) */
};

/* "Connects to any filter" in the pin setup table is the zero GUID.
 * (CLSID_NULL in the 1999 headers is the Null Renderer class CLSID,
 * which is not what this field wants.) */
static const CLSID CLSID_AnyFilter = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};

/* Pin definition */
const AMOVIESETUP_PIN sudPins[] = {
    {
        YC76_PIN_NAME,          /* Pin name */
        FALSE,                  /* Is rendered */
        TRUE,                   /* Is output */
        FALSE,                  /* Can have zero instances */
        FALSE,                  /* Can have multiple instances */
        &CLSID_AnyFilter,       /* Connects to any filter (zero GUID) */
        NULL,                   /* Connects to pin */
        YC76_NUM_FORMATS,       /* Number of media types */
        &sudOpPinTypes          /* Media types */
    }
};

/* Filter definition */
const AMOVIESETUP_FILTER sudYc76Filter = {
    &CLSID_Yc76SourceFilter,   /* CLSID */
    FILTER_NAME,               /* Name */
    MERIT_DO_NOT_USE,          /* Merit */
    1,                         /* Number of pins */
    sudPins                    /* Pin info */
};

/* DLL global templates */
CFactoryTemplate g_Templates[] = {
    {
        FILTER_NAME,
        &CLSID_Yc76SourceFilter,
        Yc76SourceFilter::CreateInstance,
        NULL,
        &sudYc76Filter
    }
};

int g_cTemplates = sizeof(g_Templates) / sizeof(g_Templates[0]);

/* HINSTANCE set in DllMain (used by dllsetup.cpp registration helpers) */
HINSTANCE g_hInst = NULL;

/* ==========================================================================
 * CClassFactory
 * ========================================================================== */

class CClassFactory : public IClassFactory, public CBaseObject
{
    const CFactoryTemplate *const m_pTemplate;
    ULONG m_cRef;
    static int m_cLocked;

public:
    CClassFactory(const CFactoryTemplate *pTemplate)
        : CBaseObject(NAME("Class Factory")), m_cRef(0), m_pTemplate(pTemplate)
    {
    }

    /* IUnknown */
    STDMETHODIMP QueryInterface(REFIID riid, __deref_out void **ppv);
    STDMETHODIMP_(ULONG) AddRef();
    STDMETHODIMP_(ULONG) Release();

    /* IClassFactory */
    STDMETHODIMP CreateInstance(LPUNKNOWN pUnkOuter, REFIID riid, __deref_out void **pv);
    STDMETHODIMP LockServer(BOOL fLock);

    /* allow DllCanUnloadNow to know about global server lock status */
    static BOOL IsLocked() { return (m_cLocked > 0); }
};

int CClassFactory::m_cLocked = 0;

STDMETHODIMP CClassFactory::QueryInterface(REFIID riid, __deref_out void **ppv)
{
    CheckPointer(ppv, E_POINTER);
    ValidateReadWritePtr(ppv, sizeof(PVOID));
    *ppv = NULL;

    Yc76LogGuid("factory QI riid", riid);

    if ((riid == IID_IUnknown) || (riid == IID_IClassFactory)) {
        *ppv = (LPVOID) this;
        ((LPUNKNOWN)*ppv)->AddRef();
        Yc76Log("factory QI hr=0x00000000");
        return NOERROR;
    }

    /* Strict: unknown riids get an honest E_NOINTERFACE. The 2026
       combase performs no post-construction "verification QI" with a
       stale riid (the 2026-11-23 observation was caused by the
       filter's own lenient QI fallbacks, since removed). */
    Yc76Log("factory QI hr=0x%08X", (unsigned)E_NOINTERFACE);
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CClassFactory::AddRef()
{
    return ++m_cRef;
}

STDMETHODIMP_(ULONG) CClassFactory::Release()
{
    LONG lRef = InterlockedDecrement((volatile LONG *)&m_cRef);
    if (lRef == 0) {
        delete this;
        return 0;
    }
    return lRef;
}

STDMETHODIMP CClassFactory::CreateInstance(LPUNKNOWN pUnkOuter, REFIID riid, __deref_out void **pv)
{
    CheckPointer(pv, E_POINTER);
    ValidateReadWritePtr(pv, sizeof(void *));
    *pv = NULL;

    Yc76Log("CreateInstance enter outer=%p", (void *)pUnkOuter);
    Yc76LogGuid("CreateInstance riid", riid);

    if (pUnkOuter != NULL) {
        if (IsEqualIID(riid, IID_IUnknown) == FALSE) {
            Yc76Log("CreateInstance hr=0x80004002 (aggregation)");
            return E_NOINTERFACE;
        }
    }

    HRESULT hr = NOERROR;
    CUnknown *pObj = m_pTemplate->CreateInstance(pUnkOuter, &hr);
    Yc76Log("CreateInstance construct hr=0x%08X obj=%p", (unsigned)hr,
            (void *)pObj);

    if (pObj == NULL) {
        if (SUCCEEDED(hr)) {
            hr = E_OUTOFMEMORY;
        }
        Yc76Log("CreateInstance hr=0x%08X (no object)", (unsigned)hr);
        return hr;
    }

    if (FAILED(hr)) {
        delete pObj;
        Yc76Log("CreateInstance hr=0x%08X (ctor failed)", (unsigned)hr);
        return hr;
    }

    pObj->NonDelegatingAddRef();
    hr = pObj->NonDelegatingQueryInterface(riid, pv);
    pObj->NonDelegatingRelease();

    Yc76Log("CreateInstance hr=0x%08X (QI)", (unsigned)hr);
    return hr;
}

STDMETHODIMP CClassFactory::LockServer(BOOL fLock)
{
    if (fLock) {
        m_cLocked++;
    } else {
        m_cLocked--;
    }
    return NOERROR;
}

/* ========================================================================
 * DLL Entry Points
 * ======================================================================== */

extern "C" BOOL WINAPI DllMain(HINSTANCE hModule, DWORD dwReason, LPVOID lpReserved)
{
    if (dwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_hInst = hModule;

        /* Point the loader at this DLL's own directory for any future
           runtime DLL lookups. (libusb is linked statically, so the
           filter itself has no external DLL dependencies; this only
           matters if a future dependency is added.) Safe to call here:
           kernel32 only, no other DLL initializers involved. */
        char modulePath[MAX_PATH];
        if (GetModuleFileNameA(hModule, modulePath, MAX_PATH) > 0) {
            Yc76Log("yc76filter.dll attached from: %s", modulePath);
            char *slash = strrchr(modulePath, '\\');
            if (slash) {
                *slash = '\0';
                SetDllDirectoryA(modulePath);
            }
        }
    }
    return TRUE;
}

extern "C" {
STDAPI DllGetClassObject(REFCLSID rClsID, REFIID riid, __deref_out LPVOID *ppv)
{
    *ppv = NULL;
    Yc76Log("DGCO enter");
    Yc76LogGuid("DGCO rcls", rClsID);
    Yc76LogGuid("DGCO riid", riid);
    if (!(riid == IID_IUnknown) && !(riid == IID_IClassFactory)) {
        Yc76Log("DGCO hr=0x80004002 (riid not IUnknown/IClassFactory)");
        return E_NOINTERFACE;
    }

    for (int i = 0; i < g_cTemplates; i++) {
        const CFactoryTemplate *pT = &g_Templates[i];
        if (pT->IsClassID(rClsID)) {
            *ppv = (LPVOID) (LPUNKNOWN) new CClassFactory(pT);
            if (*ppv == NULL) {
                Yc76Log("DGCO hr=0x8007000E (OOM)");
                return E_OUTOFMEMORY;
            }
            ((LPUNKNOWN)*ppv)->AddRef();
            Yc76Log("DGCO hr=0x00000000");
            return NOERROR;
        }
    }
    Yc76Log("DGCO hr=0x80040111 (class not in templates)");
    return CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI DllCanUnloadNow(void)
{
    if (CClassFactory::IsLocked() || CBaseObject::ObjectsActive()) {
        return S_FALSE;
    }
    return S_OK;
}

/* ========================================================================
 * COM Registration (direct registry writes)
 *
 * Deliberately NOT AMovieDllRegisterServer2: the baseclasses version
 * routes registration through the system IFilterMapper2 "filter cache"
 * component, which is not registered on this Windows version
 * (CoCreateInstance(CLSID_FilterMapper2) = REGDB_E_CLASSNOTREG) and
 * whose legacy path crashed with an access violation when invoked
 * elevated (observed 2026-11-23; regsvr32 dies with no dialog).
 *
 * What makes a capture filter show up in DirectShow device lists
 * (VLC, ICreateDevEnum, ...) is the per-category Instance entry that
 * the System Device Enumerator (CLSID_SystemDeviceEnum) walks:
 *
 *   CLSID\{category}\Instance\{filter CLSID}
 *       CLSID         (REG_SZ)     = {filter CLSID}
 *       FriendlyName  (REG_SZ)     = filter friendly name
 *       Merit         (REG_DWORD)  = 0x00400000
 *       FilterData    (REG_BINARY) = pin/media-type info, version 2
 *
 * plus the regular COM server keys:
 *
 *   CLSID\{...}                          = friendly name
 *   CLSID\{...}\InprocServer32          = DLL path, ThreadingModel=Both
 *   CLSID\{...}\Implemented Categories\{...}
 *
 * New keys under HKCR are created in the current user's hive
 * (HKCU\SOFTWARE\Classes), i.e. a normal (non-admin) regsvr32 run
 * registers the filter for the current user.
 * ======================================================================== */

/* FilterData blob (version 2, layout as used by the system filters,
 * e.g. the "DirectShow Filters" category entries):
 *
 *   offset 0:   DWORD version  = 2
 *   offset 4:   DWORD merit    = 0x00400000
 *   offset 8:   DWORD cPins    = 1
 *   offset 12:  DWORD reserved = 0
 *   offset 16:  pin record (24 B):
 *       DWORD token "0pi3", DWORD flags (0x08 = output pin),
 *       DWORD 0, DWORD nTypes = 1, DWORD 0, DWORD 0
 *   offset 40:  type record (16 B):
 *       DWORD token "0ty3", DWORD 0, DWORD offMajor = 56,
 *       DWORD offSubtype = 72
 *   offset 56:  GUID MEDIATYPE_Video
 *   offset 72:  GUID MEDIASUBTYPE_YUY2
 */
static const BYTE YC76_FILTERDATA[] = {
    0x02, 0x00, 0x00, 0x00,   /* version 2            */
    0x00, 0x00, 0x40, 0x00,   /* merit 0x00400000     */
    0x01, 0x00, 0x00, 0x00,   /* 1 pin                */
    0x00, 0x00, 0x00, 0x00,   /* reserved             */
    '0', 'p', 'i', '3',       /* pin token "0pi3"     */
    0x08, 0x00, 0x00, 0x00,   /* flags: output pin    */
    0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00,   /* 1 media type         */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    '0', 't', 'y', '3',       /* type token "0ty3"    */
    0x00, 0x00, 0x00, 0x00,
    0x38, 0x00, 0x00, 0x00,   /* offset 56: major type*/
    0x48, 0x00, 0x00, 0x00,   /* offset 72: subtype   */
    /* MEDIATYPE_Video  {73646976-0000-0010-8000-00AA00389B71} */
    0x73, 0x64, 0x69, 0x76, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71,
    /* MEDIASUBTYPE_YUY2 {32595559-0000-0010-8000-00AA00389B71} -
       must match the subtype the pin actually offers (2026 SDK uuids.h) */
    0x59, 0x55, 0x59, 0x32, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71,
};

/* Register the filter in a device category via the Instance entry the
 * System Device Enumerator reads (see block comment above). */
static LSTATUS Yc76RegAddInstance(const WCHAR *clsidStr, const CLSID &cat)
{
    WCHAR catStr[40];
    WCHAR key[240];
    HKEY hKey = NULL;
    LSTATUS lres;
    static const DWORD merit = 0x00400000;

    StringFromGUID2(cat, catStr, ARRAYSIZE(catStr));
    wsprintfW(key, L"CLSID\\%ls\\Instance\\%ls", catStr, clsidStr);
    lres = RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, NULL, 0,
                            KEY_WRITE, NULL, &hKey, NULL);
    if (lres != ERROR_SUCCESS || !hKey)
        return lres;

    lres = RegSetValueExW(hKey, L"CLSID", 0, REG_SZ, (LPBYTE)clsidStr,
                           (lstrlenW(clsidStr) + 1) * sizeof(WCHAR));
    if (lres == ERROR_SUCCESS)
        lres = RegSetValueExW(hKey, L"FriendlyName", 0, REG_SZ,
                               (LPBYTE)FILTER_NAME,
                               (lstrlenW(FILTER_NAME) + 1) * sizeof(WCHAR));
    if (lres == ERROR_SUCCESS)
        lres = RegSetValueExW(hKey, L"Merit", 0, REG_DWORD,
                               (LPBYTE)&merit, sizeof(merit));
    if (lres == ERROR_SUCCESS)
        lres = RegSetValueExW(hKey, L"FilterData", 0, REG_BINARY,
                               (LPBYTE)YC76_FILTERDATA, sizeof(YC76_FILTERDATA));

    RegCloseKey(hKey);
    return lres;
}

static LSTATUS Yc76RegAddCategory(const WCHAR *clsidStr, const CLSID &cat)
{
    WCHAR catStr[40];
    WCHAR key[200];
    HKEY hKey = NULL;
    LSTATUS lres;

    StringFromGUID2(cat, catStr, ARRAYSIZE(catStr));
    wsprintfW(key, L"CLSID\\%ls\\Implemented Categories\\%ls", clsidStr, catStr);
    lres = RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, NULL, 0,
                            KEY_WRITE, NULL, &hKey, NULL);
    if (hKey)
        RegCloseKey(hKey);
    return lres;
}

static HRESULT Yc76RegisterFilter(void)
{
    WCHAR clsidStr[40];
    WCHAR key[200];
    LSTATUS lres;
    HKEY hKey = NULL;
    HKEY hSub = NULL;

    StringFromGUID2(CLSID_Yc76SourceFilter, clsidStr, ARRAYSIZE(clsidStr));
    wsprintfW(key, L"CLSID\\%ls", clsidStr);

    /* CLSID key with the filter's friendly name */
    lres = RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, NULL, 0,
                            KEY_WRITE, NULL, &hKey, NULL);
    if (lres != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(lres);

    lres = RegSetValueExW(hKey, NULL, 0, REG_SZ, (LPBYTE)FILTER_NAME,
                           (lstrlenW(FILTER_NAME) + 1) * sizeof(WCHAR));

    /* InprocServer32: full DLL path + ThreadingModel */
    if (lres == ERROR_SUCCESS) {
        WCHAR path[MAX_PATH];

        wsprintfW(key, L"CLSID\\%ls\\InprocServer32", clsidStr);
        lres = RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, NULL, 0,
                                KEY_WRITE, NULL, &hSub, NULL);
        if (lres == ERROR_SUCCESS &&
            GetModuleFileNameW(g_hInst, path, MAX_PATH) > 0) {
            lres = RegSetValueExW(hSub, NULL, 0, REG_SZ, (LPBYTE)path,
                                   (lstrlenW(path) + 1) * sizeof(WCHAR));
            if (lres == ERROR_SUCCESS)
                lres = RegSetValueExW(hSub, L"ThreadingModel", 0, REG_SZ,
                                       (LPBYTE)L"Both", 5 * sizeof(WCHAR));
        }
        if (hSub) {
            RegCloseKey(hSub);
            hSub = NULL;
        }
    }

    /* Device category Instance entry: this is what makes the filter
     * visible to the System Device Enumerator (VLC & co.) */
    if (lres == ERROR_SUCCESS) {
        LSTATUS catRes = Yc76RegAddInstance(clsidStr, CATID_VideoInputDevice);
        if (catRes == ERROR_SUCCESS)
            catRes = Yc76RegAddCategory(clsidStr, CATID_MediaSource);
        if (catRes == ERROR_SUCCESS)
            catRes = Yc76RegAddCategory(clsidStr, CATID_VideoInputDevice);
        if (catRes != ERROR_SUCCESS)
            lres = catRes;
    }

    RegCloseKey(hKey);
    return (lres == ERROR_SUCCESS) ? S_OK : HRESULT_FROM_WIN32(lres);
}

static HRESULT Yc76UnregisterFilter(void)
{
    WCHAR clsidStr[40];
    WCHAR key[80];
    WCHAR instKey[240];
    WCHAR catStr[40];
    LSTATUS lres;

    StringFromGUID2(CLSID_Yc76SourceFilter, clsidStr, ARRAYSIZE(clsidStr));
    wsprintfW(key, L"CLSID\\%ls", clsidStr);

    lres = RegDeleteTreeW(HKEY_CLASSES_ROOT, key);

    /* Also remove the device category Instance entries */
    StringFromGUID2(CATID_VideoInputDevice, catStr, ARRAYSIZE(catStr));
    wsprintfW(instKey, L"CLSID\\%ls\\Instance\\%ls", catStr, clsidStr);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, instKey);
    StringFromGUID2(CATID_MediaSource, catStr, ARRAYSIZE(catStr));
    wsprintfW(instKey, L"CLSID\\%ls\\Instance\\%ls", catStr, clsidStr);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, instKey);

    return (lres == ERROR_SUCCESS || lres == ERROR_FILE_NOT_FOUND)
               ? S_OK
               : HRESULT_FROM_WIN32(lres);
}

STDAPI DllRegisterServer(void)
{
    return Yc76RegisterFilter();
}

STDAPI DllUnregisterServer(void)
{
    return Yc76UnregisterFilter();
}
} /* extern "C" */

/* ========================================================================
 * Yc76Pin Implementation
 * ======================================================================== */

void Yc76Pin::InitMediaType(void)
{
    VIDEOINFOHEADER *pvi;
    BITMAPINFOHEADER *pbmi;

    m_mt.ResetFormatBuffer();

    m_mt.SetType(&MEDIATYPE_Video);
    m_mt.SetSubtype(m_formatIndex == YC76_FORMAT_YV12 ? &MEDIASUBTYPE_YV12 : &MEDIASUBTYPE_YUY2);
    m_mt.SetFormatType(&FORMAT_VideoInfo);
    m_mt.SetTemporalCompression(FALSE);

    pvi = (VIDEOINFOHEADER *)m_mt.AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
    if (!pvi) {
        return;
    }

    pbmi = &pvi->bmiHeader;
    ZeroMemory(pbmi, sizeof(*pbmi));
    pbmi->biSize = sizeof(BITMAPINFOHEADER);
    pbmi->biWidth = m_width;
    pbmi->biHeight = m_height;
    pbmi->biPlanes = 1;
    /* Bit depth: YUY2 = 16bpp, YV12 = 12bpp (planar) */
    pbmi->biBitCount = (m_formatIndex == YC76_FORMAT_YV12) ? 12 : 16;
    pbmi->biCompression = (m_formatIndex == YC76_FORMAT_YV12)
        ? MAKEFOURCC('I', '4', '2', '0')   /* YV12 */
        : MAKEFOURCC('Y', 'U', 'Y', '2');  /* YUY2 */
    pbmi->biSizeImage = (m_formatIndex == YC76_FORMAT_YV12)
        ? (DWORD)(m_width * m_height * 3 / 2)
        : (DWORD)(m_width * m_height * 2);

    pvi->AvgTimePerFrame = m_rtFrameLength;
    pvi->rcSource.left = 0;
    pvi->rcSource.top = 0;
    pvi->rcSource.right = m_width;
    pvi->rcSource.bottom = m_height;
    pvi->rcTarget = pvi->rcSource;

    m_mt.SetSampleSize((ULONG)pbmi->biSizeImage);
    ::fprintf(stderr, "[bc] Yc76 InitMediaType maj=%08lX sub=%08lX cbFmt=%lu sz=%lu\n",
              (unsigned long)m_mt.majortype.Data1, (unsigned long)m_mt.subtype.Data1,
              (unsigned long)m_mt.cbFormat, (unsigned long)m_mt.lSampleSize);
}

void Yc76Pin::ApplyFormat(int width, int height, int fps, int formatIndex)
{
    m_width = width;
    m_height = height;
    m_fps = fps;
    m_formatIndex = formatIndex;
    m_rtFrameLength = (m_fps > 0) ? (LONGLONG)(YC76_TICKS_PER_SEC / m_fps) : 0;
    InitMediaType();
}

/* 2026-12-10 (policy v3, dynamic resolutions): enumerate the FULL
   table - all YC76_NUM_RESOLUTIONS x YC76_NUM_FORMATS entries - in
   an order that keeps every caller on the fast default:
     index 0       = configured format at the configured resolution
                     (MPC-BE simply takes index 0);
     index 1..N-2  = every OTHER resolution in table order, both
                     pixel formats each;
     index N-1     = the configured resolution with the OTHER format.
   The last slot matters: the 2026 quartz sweep commits every
   enumerated type through SetFormat IN ORDER and keeps the LAST
   commit (live traces 21:30/21:32, pids 39588/37076: VLC's sweep
   once ended on 320x240 YV12 = mode 11 @ 3 fps). Parking the
   configured resolution last keeps the sweep on the fast default.
   Why the full table is safe now (it was NOT under policy v2):
   SetFormat / SetMode / SelectFormat / ipin SetMediaType APPLY a
   resolution change (policy v3), so libdshowcapture/OBS - which
   builds its resolution dropdown from this enumeration and trusts
   the S_OK (device.cpp only checks FAILED(hr), never re-reads the
   type) - gets the type it asked for. The old S_OK-but-IGNORED
   answer was the black-video trap (option C, live trace pid 36508,
   22:30-22:32): a dropdown entry the filter refused produced a
   CapturePin subtype mismatch (capture-filter.cpp:328) ->
   VFW_E_CANNOT_CONNECT (0x80040207). With dynamic apply there is
   no refused entry left. The registry (HKCU\Software\YC76Webcam)
   sets the STARTUP default and the two enumeration anchors only. */
void Yc76Pin::EnumEntry(int iIndex, int *pResIndex, int *pFmtIndex) const
{
    const int total = (int)YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS;
    if (!pResIndex || !pFmtIndex) return;
    if (iIndex < 0 || iIndex >= total) {
        *pResIndex = -1;
        *pFmtIndex = -1;
        return;
    }
    if (iIndex == 0) {                        /* configured first */
        *pResIndex = m_cfgResIndex;
        *pFmtIndex = m_cfgFmtIndex;
        return;
    }
    if (iIndex == total - 1) {                /* configured LAST */
        *pResIndex = m_cfgResIndex;
        *pFmtIndex = (m_cfgFmtIndex + 1) % YC76_NUM_FORMATS;
        return;
    }
    /* Middle slots: the other resolutions in table order, both
       formats each. */
    const int k = iIndex - 1;
    const int slot = k / YC76_NUM_FORMATS;    /* 0 .. NUM_RES-2 */
    *pFmtIndex = k % YC76_NUM_FORMATS;
    int seen = 0;
    *pResIndex = -1;
    for (int i = 0; i < (int)YC76_NUM_RESOLUTIONS; i++) {
        if (i == m_cfgResIndex) continue;
        if (seen == slot) { *pResIndex = i; break; }
        seen++;
    }
}

void Yc76Pin::Teardown(void)
{
    Yc76Log("Teardown enter usb_started=%d callback_set=%d",
            (int)m_bUsbStarted, (int)m_bCallbackSet);
    /* Detach the callback first so no frame can arrive after teardown.
     *
     * The callback is GLOBAL in the USB layer (yc76_stream.c
     * g_frame_cb). Clearing it unconditionally here would also kill a
     * CONCURRENT streaming instance's callback: throw-away enumeration
     * instances (filter enumeration / QI bursts, usb_started=0, OTC
     * never ran) hit ~Yc76Pin -> Teardown while the player streams,
     * and their clear silently stopped frame delivery mid-session (the
     * 2026-12-10 23:02 "frames died" bug that preceded the OBS hang).
     * Only THIS instance may clear what IT registered. */
    if (m_bCallbackSet) {
        yc76_set_frame_callback(NULL, NULL);
        m_bCallbackSet = FALSE;
    }

    if (m_bUsbStarted) {
        yc76_stop_stream(&m_dev);
        yc76_set_stream(&m_dev, 0);
        yc76_close(&m_dev);
        m_bUsbStarted = FALSE;
    }

    if (m_hFrameEvent) {
        CloseHandle(m_hFrameEvent);
        m_hFrameEvent = NULL;
    }
    if (m_frameBuffer) {
        free(m_frameBuffer);
        m_frameBuffer = NULL;
    }
    if (m_pYPlane) {
        free(m_pYPlane);
        m_pYPlane = NULL;
    }
    if (m_pUPlane) {
        free(m_pUPlane);
        m_pUPlane = NULL;
    }
    if (m_pVPlane) {
        free(m_pVPlane);
        m_pVPlane = NULL;
    }

    m_frameLength = 0;
    m_bNewFrame = FALSE;
    m_rtStart = 0;
    ZeroMemory(&m_dev, sizeof(m_dev));
}

Yc76Pin::Yc76Pin(HRESULT *phr, CSource *pFilter) :
    CSourceStream(NAME("YC76Pin"), phr, pFilter, YC76_PIN_NAME),
    m_width(YC76_RESOLUTIONS[YC76_DEFAULT_RES_INDEX].width),
    m_height(YC76_RESOLUTIONS[YC76_DEFAULT_RES_INDEX].height),
    m_fps(YC76_RESOLUTIONS[YC76_DEFAULT_RES_INDEX].fps),
    m_formatIndex(YC76_FORMAT_YUY2),
    m_cfgResIndex(YC76_DEFAULT_RES_INDEX),
    m_cfgFmtIndex(YC76_FORMAT_YUY2),
    m_mt(),
    m_rtFrameLength(YC76_TICKS_PER_SEC /
                      YC76_RESOLUTIONS[YC76_DEFAULT_RES_INDEX].fps),
    m_bUsbStarted(FALSE),
    m_bCallbackSet(FALSE),
    m_hFrameEvent(NULL),
    m_bNewFrame(FALSE),
    m_frameBuffer(NULL),
    m_frameLength(0),
    m_rtStart(0),
    m_pYPlane(NULL),
    m_pUPlane(NULL),
    m_pVPlane(NULL)
{
    ZeroMemory(&m_dev, sizeof(m_dev));

    /* Startup format override (2026-12-10): MPC-BE / VLC offer no UI for
       a source filter's resolutions, so the pin's compiled-in default is
       what a player sees. HKCU\Software\YC76Webcam lets the user pick
       another one without rebuilding:
         Resolution (REG_DWORD): 0 = 160x136, 1 = 176x144, 2 = 320x240
         Format     (REG_DWORD): 0 = YUY2, 1 = YV12
       Missing or invalid values fall back to YC76_DEFAULT_RES_INDEX /
       YUY2. IAMStreamConfig enumeration still offers every combination
       for players that do expose it. */
    int resIndex = YC76_DEFAULT_RES_INDEX;
    int fmtIndex = YC76_FORMAT_YUY2;
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\YC76Webcam", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 0, type = 0, cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"Resolution", NULL, &type,
                             (BYTE *)&val, &cb) == ERROR_SUCCESS &&
            type == REG_DWORD && val < (DWORD)YC76_NUM_RESOLUTIONS)
            resIndex = (int)val;
        cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"Format", NULL, &type,
                             (BYTE *)&val, &cb) == ERROR_SUCCESS &&
            type == REG_DWORD && val < (DWORD)YC76_NUM_FORMATS)
            fmtIndex = (int)val;
        RegCloseKey(hKey);
    }

    /* Policy v3 (2026-12-10, dynamic resolutions): the registry
       values above are the STARTUP contract and the enumeration
       anchors (index 0 / last index). Caller requests at any other
       TABLE resolution are APPLIED (SetFormat / SetMode /
       SelectFormat / ipin SetMediaType), like a regular webcam
       driver - except while the stream runs (hardware safety) or
       for unknown resolutions (sweep-safe S_OK+IGNORED).
       GetStreamCaps enumerates the FULL table, ordered so the
       configured resolution sits at index 0 AND last (see
       EnumEntry). Change the startup defaults via the registry. */
    m_cfgResIndex = resIndex;
    m_cfgFmtIndex = fmtIndex;

    ApplyFormat(YC76_RESOLUTIONS[resIndex].width,
                YC76_RESOLUTIONS[resIndex].height,
                YC76_RESOLUTIONS[resIndex].fps, fmtIndex);
}

Yc76Pin::~Yc76Pin()
{
    Teardown();
}

/* --------------------------------------------------------------------------
 * IAMStreamConfig
 * -------------------------------------------------------------------------- */

STDMETHODIMP Yc76Pin::SetFormat(AM_MEDIA_TYPE *pmt)
{
    if (!pmt) return E_POINTER;

    if (pmt->majortype != MEDIATYPE_Video) return E_INVALIDARG;
    if (pmt->subtype != MEDIASUBTYPE_YUY2 && pmt->subtype != MEDIASUBTYPE_YV12) return E_INVALIDARG;
    if (pmt->formattype != FORMAT_VideoInfo) return E_INVALIDARG;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    if (!pvi || pvi->bmiHeader.biSize < sizeof(BITMAPINFOHEADER)) return E_INVALIDARG;

    INT width = pvi->bmiHeader.biWidth;
    INT height = abs(pvi->bmiHeader.biHeight);
    INT fps = (pvi->AvgTimePerFrame > 0) ? (int)(YC76_TICKS_PER_SEC / pvi->AvgTimePerFrame) : 0;
    int formatIndex = (pmt->subtype == MEDIASUBTYPE_YV12) ? YC76_FORMAT_YV12 : YC76_FORMAT_YUY2;

    if (width <= 0 || height <= 0) return E_INVALIDARG;

    /* 2026-12-10: this face had NO logging - the 2026 quartz / VLC
       negotiated 320x240 YV12 through it invisibly (yc76.log showed
       only the 1999-face KS category probes, then OTC 320x240 fmt=1).
       Log every request so the negotiation is traceable. Shared by
       both stream-config faces (C6E13340 2026 + classic slots). */
    Yc76Log("streamconfig SetFormat %dx%d fps=%d fmt=%d",
            width, height, fps, formatIndex);

    /* 2026-12-10 POLICY v3 (dynamic resolutions, supersedes the
       v2 resolution-is-the-contract half; live traces pids
       39588/40616/41700 + libdshowcapture master source): a request
       at ANY table resolution is APPLIED - like a regular webcam
       driver, the caller may switch resolution through
       IAMStreamConfig. The hardware mode register is written only
       at stream start (OnThreadCreate step 3 derives it from the
       current software state via FindModeForFormat), so switching
       while the stream is STOPPED is a pure software update - no
       register write, no isoc race. Two safety rails remain:
       - unknown resolution (not in YC76_RESOLUTIONS): S_OK but
         IGNORED, keeping the 2026 quartz sweep flow intact (it
         commits every enumerated type and keeps the LAST commit;
         MPC-BE takes enumeration index 0).
       - resolution change WHILE the stream runs (m_bUsbStarted):
         S_OK but IGNORED - the sensor mode cannot be switched
         under a running isoc stream (off->write->on requirement);
         the caller must stop the graph first (OBS/libdshowcapture
         does: SetupVideoCapture runs before Run).
       The pixel format stays negotiable at any resolution (policy
       v2's OBS path: libdshowcapture scores planar formats above
       packed ones, commits the pick here and locks expectedSubType
       to it, device.cpp:363 - an ignored answer caused the black
       video, VFW_E_NO_ACCEPTABLE_TYPES). m_cfgResIndex/m_cfgFmtIndex
       remain the registry contract - the enumeration anchors
       (index 0 / last index) - never rewritten by caller requests.
       TABLE fps applies (caller AvgTimePerFrame is advisory). */
    int resIndex = -1;
    for (int i = 0; i < (int)YC76_NUM_RESOLUTIONS; i++) {
        if (YC76_RESOLUTIONS[i].width == width &&
            YC76_RESOLUTIONS[i].height == height) {
            resIndex = i;
            break;
        }
    }
    if (resIndex < 0) {
        Yc76Log("streamconfig SetFormat -> IGNORED (unknown %dx%d; "
                "not in the resolution table)", width, height);
        return S_OK;
    }
    yc76_resolution_t res = YC76_RESOLUTIONS[resIndex];
    if ((width != m_width || height != m_height) && m_bUsbStarted) {
        Yc76Log("streamconfig SetFormat -> IGNORED %dx%d (stream "
                "running; stop the graph before switching mode)",
                width, height);
        return S_OK;
    }
    Yc76Log("streamconfig SetFormat -> ApplyFormat %dx%d fps=%d fmt=%d "
            "(was %dx%d fmt=%d)",
            res.width, res.height, res.fps, formatIndex,
            m_width, m_height, m_formatIndex);
    ApplyFormat(res.width, res.height, res.fps, formatIndex);

    return S_OK;
}

STDMETHODIMP Yc76Pin::GetFormat(AM_MEDIA_TYPE **ppmt)
{
    if (!ppmt) return E_POINTER;

    Yc76Log("streamconfig2026 GetFormat");
    CAutoLock lock(&m_csQueue);
    *ppmt = CreateMediaType(&m_mt);
    return *ppmt ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP Yc76Pin::GetNumberOfCapabilities(int *piCount, int *piSize)
{
    if (!piCount || !piSize) return E_POINTER;
    /* Policy v3 (2026-12-10): the FULL table is enumerated again
       (all resolutions x formats); resolution changes are applied
       now, so every dropdown entry is deliverable. See EnumEntry
       for the order (configured first, configured LAST). */
    *piCount = (int)YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS;
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    Yc76Log("streamconfig2026 GetNumberOfCapabilities -> %d",
            (int)YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS);
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetStreamCaps(int iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC)
{
    int resIndex, fmtIndex;

    if (!ppmt) return E_POINTER;

    /* Policy v3 (2026-12-10): full table enumerated - index 0 =
       configured, last index = configured res/other format.
       See EnumEntry. */
    EnumEntry(iIndex, &resIndex, &fmtIndex);

    if (resIndex < 0 || resIndex >= (int)YC76_NUM_RESOLUTIONS) return E_INVALIDARG;

    *ppmt = CreateMediaType(&m_mt);
    if (!*ppmt) return E_OUTOFMEMORY;

    /* Per-entry media type fields (2026-12-10 fix): CreateMediaType
       copies the CURRENT m_mt, so without this overwrite biBitCount /
       biCompression / biSizeImage / rcSource / lSampleSize still
       described the current format - a 2026 stack sizing sample
       buffers from them saw wrong numbers for every entry but the
       current one. */
    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)(*ppmt)->pbFormat;
    if (pvi) {
        yc76_resolution_t res = YC76_RESOLUTIONS[resIndex];
        DWORD imgSize = (fmtIndex == YC76_FORMAT_YV12)
            ? (DWORD)(res.width * res.height * 3 / 2)
            : (DWORD)(res.width * res.height * 2);
        pvi->bmiHeader.biWidth = res.width;
        pvi->bmiHeader.biHeight = res.height;
        pvi->bmiHeader.biPlanes = 1;
        pvi->bmiHeader.biBitCount = (fmtIndex == YC76_FORMAT_YV12) ? 12 : 16;
        pvi->bmiHeader.biCompression = (fmtIndex == YC76_FORMAT_YV12)
            ? MAKEFOURCC('I', '4', '2', '0')
            : MAKEFOURCC('Y', 'U', 'Y', '2');
        pvi->bmiHeader.biSizeImage = imgSize;
        pvi->AvgTimePerFrame = YC76_TICKS_PER_SEC / res.fps;
        pvi->rcSource.left = 0;
        pvi->rcSource.top = 0;
        pvi->rcSource.right = res.width;
        pvi->rcSource.bottom = res.height;
        pvi->rcTarget = pvi->rcSource;
        (*ppmt)->lSampleSize = imgSize;
    }
    (*ppmt)->subtype = (fmtIndex == YC76_FORMAT_YV12) ? MEDIASUBTYPE_YV12 : MEDIASUBTYPE_YUY2;

    Yc76Log("streamconfig2026 GetStreamCaps iIndex=%d -> %dx%d fmt=%d",
            iIndex,
            pvi ? pvi->bmiHeader.biWidth : 0,
            pvi ? pvi->bmiHeader.biHeight : 0, fmtIndex);

    if (pSCC) {
        VIDEO_STREAM_CONFIG_CAPS *pvscc = (VIDEO_STREAM_CONFIG_CAPS *)pSCC;
        ZeroMemory(pvscc, sizeof(*pvscc));
        pvscc->guid = MEDIATYPE_Video;
        pvscc->VideoStandard = AnalogVideo_None;
        pvscc->InputSize.cx = YC76_RESOLUTIONS[resIndex].width;
        pvscc->InputSize.cy = YC76_RESOLUTIONS[resIndex].height;
        pvscc->MinOutputSize = pvscc->InputSize;
        pvscc->MaxOutputSize = pvscc->InputSize;
        pvscc->MinFrameInterval = YC76_TICKS_PER_SEC / YC76_RESOLUTIONS[resIndex].fps;
        pvscc->MaxFrameInterval = pvscc->MinFrameInterval;
    }

    return S_OK;
}

/* --------------------------------------------------------------------------
 * IAMStreamConfig1999 (classic 1999 vtable order, GUID 31EFAC30)
 *
 * The same GUID is 26100's IKsPropertySet (Set/Get/QuerySupported),
 * and the 2026 quartz graph manager QIs pins with it. Each slot must
 * therefore survive BOTH sides:
 *
 *   1999 face slot                 2026 IKsPropertySet in the same slot
 *   GetFormat@3                    Set(REFGUID, ULONG, ...)
 *                                  RDX = &PropSet (version-1 GUID)
 *   GetNumberOfCapabilities@4      Get(REFGUID, ULONG, ...)
 *                                  RDX = &PropSet, R8 = Id (small)
 *   GetStreamCaps@5                QuerySupported(REFGUID, ULONG, ULONG *)
 *                                  RDX = &PropSet (pointer),
 *                                  R8 = Id, R9 = pTypeSupport
 *
 * Dispatch discriminators (no unsafe reads):
 *  - slot 3: a 2026 Set passes a pointer to a version-1 GUID in RDX
 *    (Data1 != 0, Data3 in 0x1000-0x1FFF). A classic GetFormat passes
 *    a pointer to an AM_MEDIA_TYPE* slot whose content is NULL
 *    (players initialize it) or a stale 64-bit user pointer - canonical
 *    user pointers have 0x0000 in bytes 6-7, so they can never look
 *    like a version-1 GUID.
 *  - slot 4: a 2026 Get puts a small ULONG Id in R8 (< 0x10000); a
 *    classic call puts a real pointer (>= 0x10000).
 *  - slot 5: a 2026 QuerySupported puts a real pointer (&PropSet,
 *    >= 0x10000) in RDX; a classic call puts the small format index
 *    (< 0x10000). [The first draft tested the wrong register here and
 *    routed every classic call into the KS no-op path - that is what
 *    broke VLC/MPC-BE format enumeration on 2026-11-25.]
 * A 2026 KS call ends in E_PROP_SET_UNSUPPORTED without writing
 * anything caller-visible; a classic call runs the real
 * implementation.
 * -------------------------------------------------------------------------- */

/* True if p points at committed, writable memory (safe to write through). */
static bool Yc76PointerIsWritable(const void *p)
{
    if ((uintptr_t)p < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(p, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD prot = mbi.Protect & 0xFF;
    if (prot == PAGE_NOACCESS || (prot & PAGE_GUARD)) return false;
    return (prot & (PAGE_READWRITE | PAGE_WRITECOPY |
                    PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

/* 2026 quartz (CaptureGraphBuilder2::RenderStream -> FindPin) probes
 * pin categories through IKsPropertySet (26100 re-issued 31EFAC30 as
 * IKsPropertySet, so the probe lands on the 1999 stream-config face:
 * slot 4 = Get, slot 5 = QuerySupported). Answer with a capture
 * category, or every 2026 graph builder sees a category-less pin.
 *
 * The 26100 SDK re-issued BOTH the property set ID and the category
 * GUID (shared\uuids.h: AMPROPSETID_Pin / PIN_CATEGORY_CAPTURE); the
 * 1999 values are kept for classic callers. The 2026 set ID was
 * verified byte-exact from the live 2026 quartz trace
 * (slot4 Get propset 01 f1 00 9b 67 15 d1 11 ...).
 * AMPROPERTY_PIN_CATEGORY = 0 in both eras (strmif.h L13007). */
static const GUID Yc76PinAttributes_2026 =
    { 0x9b00f101, 0x1567, 0x11d1, { 0xb3, 0xf1, 0x00, 0xaa, 0x00, 0x37, 0x61, 0xc5 } };
static const GUID Yc76PinCaptureCategory_2026 =
    { 0xfb6c4281, 0x0353, 0x11d1, { 0x90, 0x5f, 0x00, 0x00, 0xc0, 0xcc, 0x16, 0xba } };
static const GUID Yc76PinAttributes_1999 =
    { 0x9bf10001, 0x1567, 0x11d1, { 0xb3, 0xf1, 0x00, 0xaa, 0x00, 0x37, 0x61, 0xc5 } };
static const GUID Yc76PinCaptureCategory_1999 =
    { 0x64bedecc, 0x00d1, 0x11d0, { 0xa9, 0x7e, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } };

static bool Yc76LooksLikeVersion1Guid(const void *p)
{
    if ((SIZE_T)p < 0x10000) return false;
    const GUID *g = (const GUID *)p;
    return g->Data1 != 0 && g->Data3 >= 0x1000 && g->Data3 < 0x2000;
}

STDMETHODIMP Yc76Pin::GetFormat1999(AM_MEDIA_TYPE **ppmt, ULONG ulPropId)
{
    Yc76Log("streamconfig1999 GetFormat ppmt=%p\n", (const void **)ppmt);
    /* 2026 IKsPropertySet::Set(REFGUID, ULONG, ...) -> safe no-op.
       Log which PropSet/Id the 2026 quartz sends (diagnostic). */
    if (Yc76LooksLikeVersion1Guid(ppmt))
    {
        Yc76LogGuidPtr("streamconfig1999 slot3 KS Set propset", (const void *)ppmt);
        Yc76Log("streamconfig1999 slot3 KS Set id=%u\n", (unsigned)ulPropId);
        return E_PROP_SET_UNSUPPORTED;
    }
    /* Classic GetFormat. */
    if (!ppmt) return E_POINTER;

    CAutoLock lock(&m_csQueue);
    *ppmt = CreateMediaType(&m_mt);
    return *ppmt ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP Yc76Pin::GetNumberOfCapabilities1999(int *piCount, int *piSize,
        void *pPropertySets, ULONG PropertySetLength,
        void *pInstance, ULONG InstanceLength,
        void *pPropertyData, ULONG PropertyDataLength,
        ULONG *pBytesReturned)
{
    /* Cosmetic: log the dereferenced values too - on the 1999
     * IAMStreamConfig path these are the in/out int count & size; on
     * the 2026 IKsPropertySet path they are PropSet GUID / data
     * pointers, where the pointer value is the informative one. */
    Yc76Log("streamconfig1999 GetNumberOfCapabilities piCount=%p (val=%ld) piSize=%p (val=%ld)\n",
            (void *)piCount, piCount ? (long)*piCount : -1L,
            (void *)piSize, piSize ? (long)*piSize : -1L);
    /* 2026 IKsPropertySet::Get(REFGUID, ULONG Id, ...): R8 = Id.
       2026 quartz FindPin asks for the pin category here:
       Get(PinAttributes, KSPROPERTY_PIN_CATEGORY = 0), then
       (PinAttributes, KSPROPERTY_PIN_PINTYPE = 1). Answer with a
       capture category + source pin type so the pin is recognized. */
    if ((SIZE_T)piSize < 0x10000)
    {
        /* 2026 IKsPropertySet::Get(REFGUID PropSet, ULONG Id, LPVOID
           InstanceData, ULONG InstanceLength, LPVOID PropertyData,
           ULONG DataLength, ULONG *BytesReturned). REFGUID is a C++
           reference, so the GUID's ADDRESS arrives in RCX (piCount) and
           Id in RDX (piSize). The 7 args land on our 9 params as:
             pInstance        = PropertyData   (output buffer)  [rsp+32]
             InstanceLength   = DataLength                      [rsp+40]
             pPropertyData    = BytesReturned                   [rsp+48]
           Params 8/9 (PropertyDataLength / pBytesReturned) sit BEYOND
           the caller's 7 args - they are the caller's own stack and
           MUST NOT be read or written. (The previous build wrote the
           16-byte category into pPropertyData, i.e. the caller's 4-byte
           BytesReturned ULONG: a 12-byte stack overflow into quartz's
           frame -> the AV that killed VLC and MPC-BE.) */
        const GUID *pPropSet = (const GUID *)piCount;
        const ULONG id = (ULONG)piSize;
        const GUID *pCategory = NULL;
        if (pPropSet)
        {
            if (*pPropSet == Yc76PinAttributes_2026)
                pCategory = &Yc76PinCaptureCategory_2026;
            else if (*pPropSet == Yc76PinAttributes_1999)
                pCategory = &Yc76PinCaptureCategory_1999;
        }
        if (pCategory)
        {
            void  *pOut   = pInstance;         /* PropertyData  */
            ULONG  outLen = InstanceLength;     /* DataLength    */
            ULONG *pBytes = (ULONG *)pPropertyData; /* BytesReturned */
            if (id == 0) /* AMPROPERTY_PIN_CATEGORY (both eras) */
            {
                if (!pOut || outLen < sizeof(GUID) ||
                    !Yc76PointerIsWritable(pOut))
                {
                    /* KS size query (NULL / short buffer): report the
                       required size so the caller retries properly. */
                    if (pBytes) *pBytes = sizeof(GUID);
                    Yc76Log("streamconfig1999 slot4 KS Get PinAttributes size query (need %u) -> E_INVALIDARG\n",
                            (unsigned)sizeof(GUID));
                    return E_INVALIDARG;
                }
                memcpy(pOut, pCategory, sizeof(GUID));
                if (pBytes) *pBytes = sizeof(GUID);
                Yc76Log("streamconfig1999 slot4 KS Get PinAttributes CATEGORY -> S_OK\n");
                return S_OK;
            }
            /* id 1: 1999 AMPROPERTY_PIN_PINTYPE -> KSPIN_TYPE_SOURCE.
               2026 AMPROPERTY_PIN_MEDIUM -> not provided. */
            if (id == 1 && pPropSet && *pPropSet == Yc76PinAttributes_1999)
            {
                if (!pOut || outLen < sizeof(ULONG) ||
                    !Yc76PointerIsWritable(pOut))
                {
                    if (pBytes) *pBytes = sizeof(ULONG);
                    Yc76Log("streamconfig1999 slot4 KS Get PinAttributes PINTYPE size query (need %u) -> E_INVALIDARG\n",
                            (unsigned)sizeof(ULONG));
                    return E_INVALIDARG;
                }
                *(ULONG *)pOut = 0;   /* KSPIN_TYPE_SOURCE */
                if (pBytes) *pBytes = sizeof(ULONG);
                Yc76Log("streamconfig1999 slot4 KS Get PinAttributes PINTYPE -> S_OK\n");
                return S_OK;
            }
            Yc76Log("streamconfig1999 slot4 KS Get PinAttributes id=%u unsupported\n",
                    (unsigned)id);
            return E_PROP_SET_UNSUPPORTED;
        }
        Yc76LogGuidPtr("streamconfig1999 slot4 KS Get propset", (const void *)piCount);
        Yc76Log("streamconfig1999 slot4 KS Get id=%u\n", (unsigned)id);
        return E_PROP_SET_UNSUPPORTED;
    }
    /* Classic GetNumberOfCapabilities. */
    if (!piCount || !piSize) return E_POINTER;

    /* Policy v3 (2026-12-10): full table enumerated again - see
       EnumEntry / the 2026 face. */
    *piCount = (int)YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS;
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetStreamCaps1999(LONGLONG iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC)
{
    Yc76Log("streamconfig1999 GetStreamCaps iIndex=%I64d ppmt=%p pSCC=%p\n",
            iIndex, (const void **)ppmt, (void *)pSCC);
    /* 2026 IKsPropertySet::QuerySupported(REFGUID PropSet, ULONG Id,
       ULONG *pTypeSupport): RDX = &PropSet (a real pointer),
       R8 = Id, R9 = pTypeSupport. The classic GetStreamCaps
       (iIndex, ppmt, pSCC) passes the SMALL index in RDX - so RDX
       is the discriminator: >= 0x10000 means a 2026 KS call. */
    if ((SIZE_T)iIndex >= 0x10000) {
        /* 2026 IKsPropertySet::QuerySupported(REFGUID, ULONG, ULONG*).
           PinAttributes category/pintype are supported. */
        const GUID *pPropSet = (const GUID *)iIndex;
        const ULONG id = (ULONG)(uintptr_t)ppmt;
        if (pPropSet && id == 0 &&
            (*pPropSet == Yc76PinAttributes_2026 ||
             *pPropSet == Yc76PinAttributes_1999))
        {
            if (pSCC)
            {
                if (!Yc76PointerIsWritable(pSCC)) return E_INVALIDARG;
                *(ULONG *)pSCC = 1;   /* supported */
            }
            Yc76Log("streamconfig1999 slot5 KS QuerySupported PinAttributes id=%u -> S_OK\n",
                    (unsigned)id);
            return S_OK;
        }
        Yc76LogGuidPtr("streamconfig1999 slot5 KS QuerySupported propset",
                       (const void *)iIndex);
        Yc76Log("streamconfig1999 slot5 KS QuerySupported id=%u\n", (unsigned)id);
        if (pSCC)
        {
            if (!Yc76PointerIsWritable(pSCC)) return E_INVALIDARG;
            *(ULONG *)pSCC = 0;       /* 2026: R9 = pTypeSupport */
        }
        return E_PROP_SET_UNSUPPORTED;
    }
    /* Classic GetStreamCaps. */
    if (!ppmt) return E_POINTER;

    /* Policy v3 (2026-12-10): full table enumerated - index 0 =
       configured, last index = configured res/other format.
       See EnumEntry. */
    int resIndex, fmtIndex;
    EnumEntry((int)iIndex, &resIndex, &fmtIndex);

    if (resIndex < 0 || resIndex >= (int)YC76_NUM_RESOLUTIONS) return E_INVALIDARG;

    *ppmt = CreateMediaType(&m_mt);
    if (!*ppmt) return E_OUTOFMEMORY;

    /* Per-entry fields, same fix as the 2026 face above (stale
       biBitCount/biCompression/biSizeImage/rcSource/lSampleSize from
       the copied m_mt). */
    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)(*ppmt)->pbFormat;
    if (pvi) {
        yc76_resolution_t res = YC76_RESOLUTIONS[resIndex];
        DWORD imgSize = (fmtIndex == YC76_FORMAT_YV12)
            ? (DWORD)(res.width * res.height * 3 / 2)
            : (DWORD)(res.width * res.height * 2);
        pvi->bmiHeader.biWidth = res.width;
        pvi->bmiHeader.biHeight = res.height;
        pvi->bmiHeader.biPlanes = 1;
        pvi->bmiHeader.biBitCount = (fmtIndex == YC76_FORMAT_YV12) ? 12 : 16;
        pvi->bmiHeader.biCompression = (fmtIndex == YC76_FORMAT_YV12)
            ? MAKEFOURCC('I', '4', '2', '0')
            : MAKEFOURCC('Y', 'U', 'Y', '2');
        pvi->bmiHeader.biSizeImage = imgSize;
        pvi->AvgTimePerFrame = YC76_TICKS_PER_SEC / res.fps;
        pvi->rcSource.left = 0;
        pvi->rcSource.top = 0;
        pvi->rcSource.right = res.width;
        pvi->rcSource.bottom = res.height;
        pvi->rcTarget = pvi->rcSource;
        (*ppmt)->lSampleSize = imgSize;
    }
    (*ppmt)->subtype = (fmtIndex == YC76_FORMAT_YV12) ? MEDIASUBTYPE_YV12 : MEDIASUBTYPE_YUY2;

    Yc76Log("streamconfig1999 GetStreamCaps result iIndex=%d -> %dx%d fmt=%d",
            (int)iIndex,
            pvi ? pvi->bmiHeader.biWidth : 0,
            pvi ? pvi->bmiHeader.biHeight : 0, fmtIndex);

    if (pSCC) {
        VIDEO_STREAM_CONFIG_CAPS *pvscc = (VIDEO_STREAM_CONFIG_CAPS *)pSCC;
        ZeroMemory(pvscc, sizeof(*pvscc));
        pvscc->guid = MEDIATYPE_Video;
        pvscc->VideoStandard = AnalogVideo_None;
        pvscc->InputSize.cx = YC76_RESOLUTIONS[resIndex].width;
        pvscc->InputSize.cy = YC76_RESOLUTIONS[resIndex].height;
        pvscc->MinOutputSize = pvscc->InputSize;
        pvscc->MaxOutputSize = pvscc->InputSize;
        pvscc->MinFrameInterval = YC76_TICKS_PER_SEC / YC76_RESOLUTIONS[resIndex].fps;
        pvscc->MaxFrameInterval = pvscc->MinFrameInterval;
    }

    return S_OK;
}

STDMETHODIMP Yc76Pin::SetFormat1999(AM_MEDIA_TYPE *pmt)
{
    Yc76Log("streamconfig1999 SetFormat pmt=%p\n", (const void *)pmt);
    /* 1999 slot 6; 2026 IKsPropertySet has only 3 methods, so only
       classic callers can reach this. */
    return SetFormat(pmt);
}

/* --------------------------------------------------------------------------
 * IAMVideoControl
 * -------------------------------------------------------------------------- */

STDMETHODIMP Yc76Pin::GetCaps(IPin *pPin, long *pCapsFlags)
{
    if (!pCapsFlags) return E_POINTER;
    UNREFERENCED_PARAMETER(pPin);
    *pCapsFlags = 0;
    return S_OK;
}

STDMETHODIMP Yc76Pin::SetMode(IPin *pPin, long Mode)
{
    if (Mode < 0 || Mode >= (long)YC76_NUM_RESOLUTIONS) return E_INVALIDARG;
    UNREFERENCED_PARAMETER(pPin);

    Yc76Log("videocontrol SetMode %d", (int)Mode);
    /* Policy v3 (2026-12-10, dynamic resolutions): the mode switch
       is APPLIED, same rule as streamconfig SetFormat - except
       while the stream runs (the hardware mode cannot change under
       a running isoc stream). Keeps the CURRENT pixel format
       (m_formatIndex): a format negotiated through SetFormat must
       not be reset by a resolution switch. */
    yc76_resolution_t res = YC76_RESOLUTIONS[(int)Mode];
    if ((res.width != m_width || res.height != m_height) && m_bUsbStarted) {
        Yc76Log("videocontrol SetMode -> IGNORED %d (stream running)",
                (int)Mode);
        return S_OK;
    }
    ApplyFormat(res.width, res.height, res.fps, m_formatIndex);

    return S_OK;
}

STDMETHODIMP Yc76Pin::GetMode(IPin *pPin, long *pMode)
{
    if (!pMode) return E_POINTER;
    UNREFERENCED_PARAMETER(pPin);

    Yc76Log("videocontrol GetMode");
    for (int i = 0; i < (int)YC76_NUM_RESOLUTIONS; i++) {
        if (YC76_RESOLUTIONS[i].width == m_width && YC76_RESOLUTIONS[i].height == m_height) {
            *pMode = i;
            return S_OK;
        }
    }
    *pMode = 0;
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetCurrentActualFrameRate(IPin *pPin, LONGLONG *pActualFrameRate)
{
    if (!pActualFrameRate) return E_POINTER;
    UNREFERENCED_PARAMETER(pPin);
    *pActualFrameRate = m_fps;
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetMaxAvailableFrameRate(IPin *pPin, long iIndex, SIZE Dimensions, LONGLONG *pMaxRate)
{
    if (!pMaxRate) return E_POINTER;
    UNREFERENCED_PARAMETER(pPin);
    UNREFERENCED_PARAMETER(Dimensions);
    if (iIndex < 0 || iIndex >= (long)YC76_NUM_RESOLUTIONS) return E_INVALIDARG;
    *pMaxRate = YC76_RESOLUTIONS[iIndex].fps;
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetFrameRateList(IPin *pPin, long iIndex, SIZE Dimensions, long *pListSize, LONGLONG **pFrameRates)
{
    if (!pListSize || !pFrameRates) return E_POINTER;
    UNREFERENCED_PARAMETER(pPin);
    UNREFERENCED_PARAMETER(Dimensions);
    if (iIndex < 0 || iIndex >= (long)YC76_NUM_RESOLUTIONS) return E_INVALIDARG;

    *pListSize = 1;
    *pFrameRates = (LONGLONG *)CoTaskMemAlloc(sizeof(LONGLONG));
    if (!*pFrameRates) return E_OUTOFMEMORY;
    (*pFrameRates)[0] = YC76_RESOLUTIONS[iIndex].fps;
    return S_OK;
}

/* --------------------------------------------------------------------------
 * IAMVideoProcAmp (C6E13360) - standard camera adjustments
 *
 * Backed by the Konica register map: 0x01 white balance (0..33),
 * 0x02 brightness / 0x03 sharpness / 0x04 contrast / 0x05 saturation
 * (all 0..9). Ranges/defaults are reported to the caller in the
 * camera's NATIVE units (the V4L2/gspca convention) - players build
 * their UI from GetRange, so no 0..65535 rescaling is needed and no
 * precision is lost. The camera has no auto mode for these, so
 * capsFlags is VideoProcAmp_Flags_Manual. Register access is a libusb
 * control transfer - safe from any thread, including during isochronous
 * streaming.
 *
 * Set() follows the proven gspca_konica sequence (sd_s_ctrl):
 * stream off -> register write -> stream on. The chip applies the
 * adjustment on the stream restart.
 *
 * History: this face replaced a non-standard IAMCameraControl mapping
 * (2026-12-10) that put brightness/... on the classic CameraControl
 * property numbers (Pan/Tilt/Zoom/...); no player ever surfaced it.
 * -------------------------------------------------------------------------- */

typedef struct {
    long    property;   /* VideoProcAmp_* (strmif.h) */
    uint8_t reg;
    long    min, max, def;
    const wchar_t *cfgName;   /* HKCU\Software\YC76Webcam\<cfgName>, REG_DWORD */
} Yc76VpaRange;

static const Yc76VpaRange YC76_VPA_RANGES[] = {
    { VideoProcAmp_Brightness,   YC76_REG_BRIGHTNESS, YC76_BRIGHT_MIN,   YC76_BRIGHT_MAX,   YC76_BRIGHT_DEFAULT,   L"Brightness"   },
    { VideoProcAmp_Contrast,     YC76_REG_CONTRAST,   YC76_CONTRAST_MIN, YC76_CONTRAST_MAX, YC76_CONTRAST_DEFAULT, L"Contrast"     },
    { VideoProcAmp_Saturation,   YC76_REG_SATURATION, YC76_SAT_MIN,      YC76_SAT_MAX,      YC76_SAT_DEFAULT,      L"Saturation"   },
    { VideoProcAmp_Sharpness,    YC76_REG_SHARPNESS,  YC76_SHARP_MIN,    YC76_SHARP_MAX,    YC76_SHARP_DEFAULT,    L"Sharpness"    },
    { VideoProcAmp_WhiteBalance, YC76_REG_WHITEBAL,   YC76_WB_MIN,       YC76_WB_MAX,       YC76_WB_DEFAULT,       L"WhiteBalance" },
};

/* Registry-backed configuration (2026-12-10): MPC-BE / VLC show no UI for
   a source filter's ProcAmp values, so HKCU\Software\YC76Webcam carries the
   user's choices next to Resolution/Format. The filter applies them at
   init (step 3b), reports them through VpaGet while the device is closed,
   and VpaSet persists app-side changes back, so "cfg tool" and any
   ProcAmp-aware app stay in sync across restarts. Missing or out-of-range
   values fall back to the compiled-in default. */
static long Yc76CfgReadLong(const wchar_t *name, long def, long min, long max)
{
    HKEY hKey;
    DWORD val = 0, type = 0, cb = sizeof(val);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\YC76Webcam", 0,
                      KEY_READ, &hKey) != ERROR_SUCCESS)
        return def;
    if (RegQueryValueExW(hKey, name, NULL, &type, (BYTE *)&val, &cb) != ERROR_SUCCESS ||
        type != REG_DWORD || (long)val < min || (long)val > max) {
        RegCloseKey(hKey);
        return def;
    }
    RegCloseKey(hKey);
    return (long)val;
}

static void Yc76CfgWriteLong(const wchar_t *name, long value)
{
    HKEY hKey;
    DWORD val = (DWORD)value;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\YC76Webcam", 0, NULL,
                        0, KEY_WRITE | KEY_WOW64_64KEY, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExW(hKey, name, 0, REG_DWORD, (const BYTE *)&val, sizeof(val));
    RegCloseKey(hKey);
}

static const Yc76VpaRange *Yc76VpaLookup(long property)
{
    for (size_t i = 0; i < sizeof(YC76_VPA_RANGES) / sizeof(YC76_VPA_RANGES[0]); i++) {
        if (YC76_VPA_RANGES[i].property == property)
            return &YC76_VPA_RANGES[i];
    }
    return NULL;
}

STDMETHODIMP Yc76Pin::GetRange(long Property, long *pMin, long *pMax,
                                long *pSteppingDelta, long *pDefault,
                                long *pCapsFlags)
{
    if (!pMin || !pMax || !pSteppingDelta || !pDefault || !pCapsFlags)
        return E_POINTER;

    const Yc76VpaRange *r = Yc76VpaLookup(Property);
    if (!r) return E_FAIL;   /* hue / gamma / color-enable / backlight / gain: not supported */

    *pMin = r->min;
    *pMax = r->max;
    *pSteppingDelta = 1;
    *pDefault = r->def;
    *pCapsFlags = VideoProcAmp_Flags_Manual;   /* manual-only camera */
    Yc76Log("procamp GetRange prop=%d -> [%d..%d] def=%d",
            (int)Property, (int)r->min, (int)r->max, (int)r->def);
    return S_OK;
}

STDMETHODIMP Yc76Pin::Set(long Property, long lValue, long Flags)
{
    const Yc76VpaRange *r = Yc76VpaLookup(Property);
    if (!r) return E_FAIL;
    if (lValue < r->min || lValue > r->max) return E_INVALIDARG;
    UNREFERENCED_PARAMETER(Flags);   /* manual only; auto flag is accepted and treated as manual */

    if (!m_dev.handle) {
        Yc76Log("procamp Set prop=%d val=%d: device not open", (int)Property, (int)lValue);
        return E_FAIL;
    }

    /* gspca_konica sd_s_ctrl sequence: stream off -> write -> stream on.
       The chip applies the adjustment register on the stream restart. */
    int ret = yc76_set_stream(&m_dev, 0);
    if (ret == YC76_OK)
        ret = yc76_reg_write(&m_dev, (uint8_t)lValue, r->reg);
    if (ret == YC76_OK)
        ret = yc76_set_stream(&m_dev, 1);
    if (ret == YC76_OK)
        Yc76CfgWriteLong(r->cfgName, lValue);   /* persist app-side change */
    Yc76Log("procamp Set prop=%d reg=0x%02x val=%d ret=%d",
            (int)Property, (int)r->reg, (int)lValue, ret);
    return (ret == YC76_OK) ? S_OK : E_FAIL;
}

STDMETHODIMP Yc76Pin::Get(long Property, long *lValue, long *Flags)
{
    if (!lValue || !Flags) return E_POINTER;

    const Yc76VpaRange *r = Yc76VpaLookup(Property);
    if (!r) return E_FAIL;

    *Flags = VideoProcAmp_Flags_Manual;

    if (m_dev.handle) {
        uint8_t buf[2] = { 0, 0 };
        int ret = yc76_reg_read(&m_dev, r->reg, buf, sizeof(buf));
        if (ret == YC76_OK) {
            *lValue = buf[0];
            Yc76Log("procamp Get prop=%d -> %d", (int)Property, (int)*lValue);
            return S_OK;
        }
        Yc76Log("procamp Get prop=%d: reg read failed (%d), returning default", (int)Property, ret);
    }
    /* Device not open (or read failed): report the configured value
       (registry override, else compiled-in default). */
    *lValue = Yc76CfgReadLong(r->cfgName, r->def, r->min, r->max);
    return S_OK;
}

HRESULT Yc76Pin::SelectFormat(int resIndex, int fmtIndex)
{
    if (resIndex < 0 || resIndex >= (int)YC76_NUM_RESOLUTIONS) return E_INVALIDARG;
    if (fmtIndex < 0 || fmtIndex >= YC76_NUM_FORMATS) return E_INVALIDARG;

    Yc76Log("pin SelectFormat res=%d fmt=%d", resIndex, fmtIndex);
    /* Policy v3 (2026-12-10, dynamic resolutions): same rule as
       streamconfig SetFormat - the switch is APPLIED unless the
       stream runs (this path is reached through iamvideodevice
       SetCaptureFormat, whose index space is the linear table). */
    yc76_resolution_t res = YC76_RESOLUTIONS[resIndex];
    if ((res.width != m_width || res.height != m_height) && m_bUsbStarted) {
        Yc76Log("pin SelectFormat -> IGNORED res=%d (stream running)",
                resIndex);
        return S_OK;
    }
    CAutoLock lock(&m_csQueue);
    ApplyFormat(res.width, res.height, res.fps, fmtIndex);
    return S_OK;
}

/* --------------------------------------------------------------------------
 * FillBuffer - base class worker thread entry point
 * -------------------------------------------------------------------------- */

HRESULT Yc76Pin::FillBuffer(IMediaSample *pSamp)
{
    HRESULT hr;
    BYTE *pBuffer = NULL;
    LONG cbSample;
    DWORD waitResult;

    if (!pSamp) return E_POINTER;

    if (!m_hFrameEvent) {
        /* No event handle at all: not a streaming source right now */
        ::fprintf(stderr, "[bc] Yc76 FillBuffer S_FALSE: ev=NULL\n");
        return S_FALSE;
    }

    /* Wait for the next converted frame.
     *
     * 1999 CSourceStream semantics: an S_FALSE from FillBuffer is EOS -
     * the worker thread then stops pushing data PERMANENTLY. The camera
     * emits a run of empty warm-up frames (used=0) right after stream-
     * on, so the first real data frame arrives well after the worker
     * thread starts. A single bounded 100 ms wait therefore misreads
     * "frame not ready yet" as "stream over" and killed the push loop
     * on its very first iteration (the "0 samples delivered" bug).
     *
     * A live source waits in bounded 100 ms chunks - but those chunks
     * only bound the WAIT, not the loop: CheckRequest runs between
     * FillBuffer calls, never inside one, so a stream that stops
     * producing frames would keep the worker here forever. The stall
     * guard below is the real escape hatch (2026-12-10 hang fix):
     * without a frame for YC76_FILL_STALL_TIMEOUT_MS the pipe is dead
     * (global callback cleared by another instance, or the WinUSB isoc
     * transfers stalled - a documented long-run instability) and
     * waiting forever would wedge the worker thread inside FillBuffer:
     * the base class never reaches GetRequest, CMD_STOP/CMD_EXIT are
     * never processed and every graph close hangs in
     * CSourceStream::Inactive -> Stop -> CallWorker. Return S_FALSE
     * (EOS) instead: DoBufferProcessingLoop unwinds to the command
     * loop, Stop/Exit/Close complete and Teardown runs. */
    ULONGLONG tFillEnter = GetTickCount64();
    for (;;) {
        if (!m_bUsbStarted) {
            ::fprintf(stderr, "[bc] Yc76 FillBuffer S_FALSE: stopped\n");
            return S_FALSE;
        }
        if (GetTickCount64() - tFillEnter >= YC76_FILL_STALL_TIMEOUT_MS) {
            Yc76Log("FillBuffer: STALL - no frame for %d ms, S_FALSE (EOS)",
                    YC76_FILL_STALL_TIMEOUT_MS);
            ::fprintf(stderr, "[bc] Yc76 FillBuffer S_FALSE: stall %d ms\n",
                      YC76_FILL_STALL_TIMEOUT_MS);
            return S_FALSE;
        }
        waitResult = WaitForSingleObject(m_hFrameEvent, 100);
        if (waitResult != WAIT_OBJECT_0)
            continue;               /* no frame yet: keep waiting */

        /* Frame event signalled: copy the converted frame out of the
           pin-owned storage. While the mutex is held the frame is
           stable (the callback cannot overwrite m_frameBuffer or
           m_frameLength). */
        CAutoLock lock(&m_csQueue);
        if (!m_bNewFrame || m_frameLength == 0) {
            /* Spurious wake: event set, frame already consumed.
               Not an EOS - just keep waiting. */
            ::fprintf(stderr, "[bc] Yc76 FillBuffer: spurious, retry\n");
            continue;
        }

        hr = pSamp->GetPointer(&pBuffer);
        if (FAILED(hr) || !pBuffer) {
            return E_FAIL;
        }

        cbSample = min((LONG)m_frameLength, pSamp->GetSize());
        CopyMemory(pBuffer, m_frameBuffer, cbSample);
        pSamp->SetActualDataLength(cbSample);

        m_bNewFrame = FALSE;
        break;
    }
    {
        static int bc_fd = 0;
        if (++bc_fd <= 3 || bc_fd % 25 == 0)
            ::fprintf(stderr, "[bc] Yc76 FillBuffer OK #%d cb=%ld\n",
                      bc_fd, (long)cbSample);
    }

    REFERENCE_TIME rtStop = m_rtStart + m_rtFrameLength;
    pSamp->SetTime(&m_rtStart, &rtStop);
    m_rtStart = rtStop;
    pSamp->SetSyncPoint(TRUE);

    return S_OK;
}

/* --------------------------------------------------------------------------
 * OnThreadCreate / OnThreadDestroy - streaming lifecycle
 * -------------------------------------------------------------------------- */

HRESULT Yc76Pin::OnThreadCreate(void)
{
    HRESULT hr = S_OK;
    int ret;

    Yc76Log("OTC enter %dx%d fmt=%d", m_width, m_height, (int)m_formatIndex);
    m_rtStart = 0;
    ZeroMemory(&m_dev, sizeof(m_dev));

    /* Scratch buffers sized for the current format */
    DWORD uvSize = (DWORD)((m_width / 2) * (m_height / 2));
    DWORD ySize = (DWORD)(m_width * m_height);
    DWORD frameSize = (m_formatIndex == YC76_FORMAT_YV12)
        ? ySize + 2 * uvSize
        : (DWORD)(m_width * m_height * 2);

    m_frameBuffer = (BYTE *)malloc(frameSize);
    m_pYPlane = (BYTE *)malloc(ySize);
    m_pUPlane = (BYTE *)malloc(uvSize);
    m_pVPlane = (BYTE *)malloc(uvSize);

    if (!m_frameBuffer || !m_pYPlane || !m_pUPlane || !m_pVPlane) {
        hr = E_OUTOFMEMORY;
        goto fail;
    }

    m_hFrameEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!m_hFrameEvent) {
        hr = E_FAIL;
        goto fail;
    }
    Yc76Log("OTC 1: buffers + event ok");

    m_bUsbStarted = FALSE;

    /* 1. Find the device */
    ret = yc76_find_device(&m_dev);
    if (ret != YC76_OK) {
        Yc76Log("OTC 2: FIND DEVICE FAILED ret=%d", ret);
        fprintf(stderr, "YC76: no camera found (ret=%d)\n", ret);
        hr = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        goto fail;
    }
    Yc76Log("OTC 2: device found");

    /* 2. Initialize (wait for boot + register check) */
    ret = yc76_init_device(&m_dev);
    if (ret != YC76_OK) {
        Yc76Log("OTC 3: INIT FAILED ret=%d", ret);
        fprintf(stderr, "YC76: device init failed (ret=%d)\n", ret);
        hr = E_FAIL;
        goto fail;
    }
    Yc76Log("OTC 3: init ok");

    /* 3. Set the camera mode matching the current format */
    uint8_t modeIndex = (uint8_t)YC76_DEFAULT_MODE;
    if (SUCCEEDED(FindModeForFormat(&modeIndex))) {
        ret = yc76_set_mode(&m_dev, modeIndex);
        if (ret != YC76_OK) {
            Yc76Log("OTC 4: SET MODE %d FAILED ret=%d", (int)modeIndex, ret);
            fprintf(stderr, "YC76: failed to set mode %d (ret=%d)\n", modeIndex, ret);
            hr = E_FAIL;
            goto fail;
        }
        Yc76Log("OTC 4: mode %d set", (int)modeIndex);
    } else {
        Yc76Log("OTC 4: no exact mode match, using default %d", (int)YC76_DEFAULT_MODE);
        fprintf(stderr, "YC76: no exact mode match, using default (mode %d)\n", YC76_DEFAULT_MODE);
        ret = yc76_set_mode(&m_dev, (uint8_t)YC76_DEFAULT_MODE);
        if (ret != YC76_OK) {
            Yc76Log("OTC 4: SET DEFAULT MODE FAILED ret=%d", ret);
            fprintf(stderr, "YC76: failed to set default mode (ret=%d)\n", ret);
            hr = E_FAIL;
            goto fail;
        }
        Yc76Log("OTC 4: default mode %d set", (int)YC76_DEFAULT_MODE);
    }

    /* 3b. Push the VPA control defaults into the chip. Players only
       QUERY ProcAmp defaults (GetRange/Get); they never write them, so
       without this the camera keeps whatever a previous experiment left
       behind and the first image contradicts the documented defaults.
       Values come from HKCU\Software\YC76Webcam (cfg tool / ProcAmp apps)
       with the compiled-in default as fallback.
       Register writes before stream-on are safe; the off->write->on
       sequence in VpaSet() is only needed while isoc URBs are in flight. */
    for (size_t vi = 0; vi < sizeof(YC76_VPA_RANGES) / sizeof(YC76_VPA_RANGES[0]); vi++) {
        const Yc76VpaRange *r = &YC76_VPA_RANGES[vi];
        long val = Yc76CfgReadLong(r->cfgName, r->def, r->min, r->max);
        yc76_reg_write(&m_dev, (uint8_t)val, r->reg);
        Yc76Log("OTC 4b: %s = %ld (reg 0x%02x)", r->cfgName, val, (int)r->reg);
    }
    Yc76Log("OTC 4b: VPA defaults applied");

    /* 4. Start the hardware stream */
    ret = yc76_set_stream(&m_dev, 1);
    if (ret != YC76_OK) {
        Yc76Log("OTC 5: SET STREAM FAILED ret=%d", ret);
        fprintf(stderr, "YC76: failed to start hardware stream (ret=%d)\n", ret);
        hr = E_FAIL;
        goto fail;
    }
    Yc76Log("OTC 5: hw stream on");

    /* 5. Start isoc transfers */
    ret = yc76_start_stream(&m_dev);
    if (ret != YC76_OK) {
        Yc76Log("OTC 6: START STREAM FAILED ret=%d", ret);
        fprintf(stderr, "YC76: failed to start USB transfers (ret=%d)\n", ret);
        hr = E_FAIL;
        goto cleanup_hardware;
    }
    Yc76Log("OTC 6: usb stream started");

    /* 6. Register the frame callback. m_bCallbackSet records the
       ownership: Teardown may only clear the global callback when THIS
       instance registered it (see Teardown). */
    yc76_set_frame_callback(&Yc76Pin::FrameCallback, this);
    m_bCallbackSet = TRUE;
    m_bUsbStarted = TRUE;

    Yc76Log("OTC 7: callback registered, S_OK");
    return S_OK;

cleanup_hardware:
    yc76_set_stream(&m_dev, 0);

fail:
    Teardown();
    return hr;
}

HRESULT Yc76Pin::OnThreadDestroy(void)
{
    Teardown();
    return S_OK;
}

/* --------------------------------------------------------------------------
 * FrameCallback - libusb worker thread entry
 * Never calls DirectShow methods - only converts + stores the frame.
 * -------------------------------------------------------------------------- */

void Yc76Pin::FrameCallback(const uint8_t *data, size_t len, uint8_t frame_num, void *user_data)
{
    Yc76Pin *pThis = (Yc76Pin *)user_data;

    if (!pThis || !pThis->m_bUsbStarted) return;
    if (!data || len == 0) return;

    DWORD ySize = (DWORD)(pThis->m_width * pThis->m_height);
    DWORD uvSize = (DWORD)((pThis->m_width / 2) * (pThis->m_height / 2));
    DWORD cbExpected = ySize + 2 * uvSize;

    if ((size_t)len < (size_t)cbExpected) return;

    HRESULT conv = S_OK;

    /* The queue lock spans the ENTIRE conversion + publish: FillBuffer
     * copies m_frameBuffer / m_frameLength under the same lock, so the
     * conversion must not overlap with it - a concurrent write tears the
     * sample (the "split image" artifact). At these frame sizes the
     * conversion costs a few microseconds, far below the ~86 ms frame
     * interval, so contention with FillBuffer is negligible. */
    {
        CAutoLock lock(&pThis->m_csQueue);

        if (pThis->m_formatIndex == YC76_FORMAT_YV12) {
            if (yc76_yuv420p_to_yv12(data, len, pThis->m_frameBuffer,
                                    (uint16_t)pThis->m_width,
                                    (uint16_t)pThis->m_height) != 0) {
                conv = E_FAIL;
            } else {
                pThis->m_frameLength = ySize + 2 * uvSize;
            }
        } else {
            /* YUY2: split into planes, then interleave */
            if (yc76_yuv420p_to_planes(data, len, pThis->m_pYPlane, pThis->m_pUPlane, pThis->m_pVPlane,
                                       (uint16_t)pThis->m_width,
                                       (uint16_t)pThis->m_height) != 0) {
                conv = E_FAIL;
            } else if (yc76_yuv420p_to_yuy2(pThis->m_pYPlane, pThis->m_pUPlane, pThis->m_pVPlane,
                                           pThis->m_frameBuffer,
                                           (uint16_t)pThis->m_width,
                                           (uint16_t)pThis->m_height) != 0) {
                conv = E_FAIL;
            } else {
                pThis->m_frameLength = ySize * 2;
            }
        }

        if (FAILED(conv)) return;
        if (pThis->m_frameLength == 0) return;

        pThis->m_bNewFrame = TRUE;
    }

    SetEvent(pThis->m_hFrameEvent);
}

/* --------------------------------------------------------------------------
 * DecideBufferSize / media type negotiation
 * -------------------------------------------------------------------------- */

/* 1996/1999-era ("classic") media type GUIDs.
 *
 * This filter is compiled against the Windows 10 SDK, whose
 * MEDIATYPE_Video / MEDIASUBTYPE_YUY2 / MEDIASUBTYPE_YV12 are the
 * WM-variant values (73646976-... / 32595559-... / 32315659-...).
 * The 1996-era quartz filters on this machine (notably the 1996
 * VideoRenderer) compare incoming media types against the classic
 * 1996 values they were compiled with and reject the WM variants
 * (VFW_E_NO_ACCEPTABLE_TYPES). The dual-era graph proxy
 * (fgproxy.dll) re-proposes a connection with these classic values
 * when a 1996-era receiver rejects the WM variant, so the
 * negotiation path below must accept BOTH families. */
static const GUID YC76_VIDEO_1996 =
    {0x73647669, 0x3031, 0x11d1, {0x8b, 0x42, 0x00, 0xa0, 0xc9, 0x11, 0xce, 0x86}};
static const GUID YC76_YUY2_1996 =
    {0x00000031, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID YC76_YV12_1996 =
    {0x00000032, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static int Yc76_IsVideoMajor(const GUID &g)
{
    return IsEqualGUID(g, MEDIATYPE_Video) ||
           IsEqualGUID(g, YC76_VIDEO_1996);
}

static int Yc76_IsYuy2(const GUID &g)
{
    return IsEqualGUID(g, MEDIASUBTYPE_YUY2) ||
           IsEqualGUID(g, YC76_YUY2_1996);
}

static int Yc76_IsYv12(const GUID &g)
{
    return IsEqualGUID(g, MEDIASUBTYPE_YV12) ||
           IsEqualGUID(g, YC76_YV12_1996);
}

/* FORMAT_VideoInfo is identical in both eras - one comparison covers
 * it. */
static int Yc76_IsVideoInfo(const GUID &g)
{
    return IsEqualGUID(g, FORMAT_VideoInfo);
}

HRESULT Yc76Pin::DecideBufferSize(IMemAllocator *pAlloc, ALLOCATOR_PROPERTIES *ppropInputRequest)
{
    ALLOCATOR_PROPERTIES actual;
    HRESULT hr;

    if (!pAlloc || !ppropInputRequest) return E_POINTER;

    DWORD cbBuffer = (m_formatIndex == YC76_FORMAT_YV12)
        ? (DWORD)(m_width * m_height * 3 / 2)
        : (DWORD)(m_width * m_height * 2);

    if (ppropInputRequest->cbBuffer < (long)cbBuffer) {
        ppropInputRequest->cbBuffer = (long)cbBuffer;
    }
    ppropInputRequest->cBuffers = 4;

    hr = pAlloc->SetProperties(ppropInputRequest, &actual);
    Yc76Log("ipin DecideBufferSize cb=%ld n=%ld hr=0x%08X",
            (long)ppropInputRequest->cbBuffer, (long)ppropInputRequest->cBuffers,
            (unsigned)hr);
    return hr;
}

HRESULT Yc76Pin::GetMediaType(int iPosition, CMediaType *pMediaType)
{
    if (iPosition != 0) return E_FAIL;
    if (!pMediaType) return E_POINTER;
    CAutoLock lock(&m_csQueue);
    /* 2026-12-10: was stderr-only ([bc] lines never reach yc76.log). */
    Yc76Log("ipin GetMediaType pos=%d maj=%08lX sub=%08lX cbFmt=%lu sz=%lu cur=%dx%d fmt=%d",
            iPosition, (unsigned long)m_mt.majortype.Data1,
            (unsigned long)m_mt.subtype.Data1, (unsigned long)m_mt.cbFormat,
            (unsigned long)m_mt.lSampleSize, m_width, m_height, m_formatIndex);
    pMediaType->Set(m_mt);
    return S_OK;
}

HRESULT Yc76Pin::GetMediaType(CMediaType *pMediaType)
{
    /* Current (connected) media type. Exposed for tools that read
       the 1-arg form; negotiation goes through CheckMediaType
       below. */
    if (!pMediaType) return E_POINTER;
    CAutoLock lock(&m_csQueue);
    Yc76Log("ipin GetMediaType (1-arg) cur=%dx%d fmt=%d",
            m_width, m_height, m_formatIndex);
    *pMediaType = m_mt;
    return S_OK;
}

/* Dual-era media type acceptance (see YC76_VIDEO_1996 above): accept
   both the 10.0-SDK WM-variant GUIDs and the classic 1996/1999
   values, then require the format to match what this pin can emit
   right now (dimensions + pixel format of the current mode). The
   base CSourceStream::CheckMediaType is an exact match and would
   reject the other era's GUIDs outright. */
HRESULT Yc76Pin::CheckMediaType(const CMediaType *pmt)
{
    if (!pmt) return E_POINTER;
    CAutoLock lock(&m_csQueue);
    /* 2026-12-10: was stderr-only ([bc] lines never reach yc76.log).
       Log proposal + verdict so the negotiation is traceable. */
    int pw = 0, ph = 0;
    if (pmt->pbFormat) {
        const VIDEOINFOHEADER *pvi0 = (const VIDEOINFOHEADER *)pmt->pbFormat;
        pw = pvi0->bmiHeader.biWidth;
        ph = abs(pvi0->bmiHeader.biHeight);
    }
    Yc76Log("ipin CheckMediaType maj=%08lX sub=%08lX fmt=%08lX cbFmt=%lu sz=%lu propose=%dx%d current=%dx%d fmt=%d",
            (unsigned long)pmt->majortype.Data1, (unsigned long)pmt->subtype.Data1,
            (unsigned long)pmt->formattype.Data1, (unsigned long)pmt->cbFormat,
            (unsigned long)pmt->lSampleSize, pw, ph,
            m_width, m_height, m_formatIndex);

    if (!Yc76_IsVideoMajor(pmt->majortype)) {
        Yc76Log("ipin CheckMediaType -> reject (majortype)");
        return VFW_E_TYPE_NOT_ACCEPTED;
    }
    if (!Yc76_IsVideoInfo(pmt->formattype)) {
        Yc76Log("ipin CheckMediaType -> reject (formattype)");
        return VFW_E_TYPE_NOT_ACCEPTED;
    }

    int fmtIdx = Yc76_IsYv12(pmt->subtype) ? YC76_FORMAT_YV12 : YC76_FORMAT_YUY2;
    if (fmtIdx == YC76_FORMAT_YUY2 && !Yc76_IsYuy2(pmt->subtype)) {
        Yc76Log("ipin CheckMediaType -> reject (subtype)");
        return VFW_E_TYPE_NOT_ACCEPTED;
    }
    if (fmtIdx == YC76_FORMAT_YV12 && !Yc76_IsYv12(pmt->subtype)) {
        Yc76Log("ipin CheckMediaType -> reject (subtype)");
        return VFW_E_TYPE_NOT_ACCEPTED;
    }

    /* A bare type (no format block) carries no dimension information:
       accept it and keep the current mode. The cross-era negotiation
       ladder in fgproxy.dll re-proposes bare types to 1996-era
       receivers, so the source must not veto them. */
    if (pmt->pbFormat) {
        const VIDEOINFOHEADER *pvi = (const VIDEOINFOHEADER *)pmt->pbFormat;
        int w = pvi->bmiHeader.biWidth;
        int h = abs(pvi->bmiHeader.biHeight);
        if (w != m_width || h != m_height || fmtIdx != m_formatIndex) {
            Yc76Log("ipin CheckMediaType -> reject (mode mismatch %dx%d fmt=%d vs current %dx%d fmt=%d)",
                    w, h, fmtIdx, m_width, m_height, m_formatIndex);
            return VFW_E_TYPE_NOT_ACCEPTED;
        }
    }
    Yc76Log("ipin CheckMediaType -> accept");
    return NOERROR;
}

HRESULT Yc76Pin::SetMediaType(const CMediaType *pmt)
{
    if (!pmt) return E_INVALIDARG;
    /* 2026-12-10: was stderr-only ([bc] lines never reach yc76.log). */
    Yc76Log("ipin SetMediaType maj=%08lX sub=%08lX fmt=%08lX cbFmt=%lu sz=%lu",
            (unsigned long)pmt->majortype.Data1, (unsigned long)pmt->subtype.Data1,
            (unsigned long)pmt->formattype.Data1, (unsigned long)pmt->cbFormat,
            (unsigned long)pmt->lSampleSize);

    /* A bare type (no format block) carries no dimension information:
       keep the current mode (the cross-era negotiation ladder in
       fgproxy.dll re-proposes bare types to 1996-era receivers). */
    if (!pmt->pbFormat)
        return S_OK;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    /* Dual-era acceptance (see Yc76_IsVideoMajor above): both the
       10.0-SDK WM-variant and the classic 1996/1999 GUIDs are valid
       for this filter. */
    if (!Yc76_IsVideoMajor(pmt->majortype) ||
        !(Yc76_IsYuy2(pmt->subtype) || Yc76_IsYv12(pmt->subtype))) {
        return E_INVALIDARG;
    }

    int width = pvi->bmiHeader.biWidth;
    int height = abs(pvi->bmiHeader.biHeight);
    int fps = (pvi->AvgTimePerFrame > 0) ? (int)(YC76_TICKS_PER_SEC / pvi->AvgTimePerFrame) : 0;
    int formatIndex = Yc76_IsYv12(pmt->subtype) ? YC76_FORMAT_YV12 : YC76_FORMAT_YUY2;

    if (width <= 0 || height <= 0) return E_INVALIDARG;

    /* Policy v3 (2026-12-10, dynamic resolutions): same rule as
       streamconfig SetFormat - any TABLE resolution is APPLIED
       (unknown -> S_OK+IGNORED sweep-safe; stream running ->
       S_OK+IGNORED hardware safety). The enumeration order protects
       the 2026 quartz sweep: its final ipin SetMediaType carries
       the LAST enumerated type, which EnumEntry parks at the
       configured resolution. */
    int resIndex = -1;
    for (int i = 0; i < (int)YC76_NUM_RESOLUTIONS; i++) {
        if (YC76_RESOLUTIONS[i].width == width &&
            YC76_RESOLUTIONS[i].height == height) {
            resIndex = i;
            break;
        }
    }
    if (resIndex < 0) {
        Yc76Log("ipin SetMediaType -> IGNORED (unknown %dx%d)",
                width, height);
        return S_OK;
    }
    yc76_resolution_t res = YC76_RESOLUTIONS[resIndex];
    if ((width != m_width || height != m_height) && m_bUsbStarted) {
        Yc76Log("ipin SetMediaType -> IGNORED %dx%d (stream running)",
                width, height);
        return S_OK;
    }
    /* Apply with the TABLE fps - the caller's AvgTimePerFrame is
       advisory, sample timing must match the isoc ceiling. */
    Yc76Log("ipin SetMediaType -> ApplyFormat %dx%d fps=%d fmt=%d "
            "(was %dx%d fmt=%d)",
            res.width, res.height, res.fps, formatIndex,
            m_width, m_height, m_formatIndex);
    ApplyFormat(res.width, res.height, res.fps, formatIndex);

    return S_OK;
}

/* --------------------------------------------------------------------------
 * NonDelegating IUnknown (expose IPin + IAMStreamConfig + IAMVideoControl)
 * -------------------------------------------------------------------------- */

STDMETHODIMP Yc76Pin::NonDelegatingQueryInterface(REFIID riid, __deref_out void **ppv)
{
    /* IAMVideoProcAmp (C6E13360): standard camera adjustments
       (brightness / contrast / saturation / sharpness / white balance).
       The GUID is identical across eras - no dual-generation split.
       Compared INLINE against immediate literals: no helper call,
       FIRST in the function, before ANY call: in the 2026-11-25 /GL
       image the identical literal check failed when placed after the
       Yc76LogGuid call, although the riid bytes were logged correct
       from the same pointer moments earlier (the same match path also
       carries a corrupted string relocation: its lea targets 8 NUL
       bytes 0x108 before the real string). In this image, no call may
       run between the riid arriving and the comparison. */
    if (riid.Data1 == 0xc6e13360 && riid.Data2 == 0x30ac && riid.Data3 == 0x11d0 &&
        riid.Data4[0] == 0xa1 && riid.Data4[1] == 0x8c && riid.Data4[2] == 0x00 &&
        riid.Data4[3] == 0xa0 && riid.Data4[4] == 0xc9 && riid.Data4[5] == 0x11 &&
        riid.Data4[6] == 0x89 && riid.Data4[7] == 0x56)
    {
        Yc76Log("pin QI: procamp literal match");
        return GetInterface((IAMVideoProcAmp *)this, ppv);
    }
    Yc76LogGuid("pin QI riid", riid);
    /* TEMP diagnostic: Data1 DWORD as the compiled comparison sees it */
    Yc76Log("pin QI Data1=0x%08X", (unsigned)riid.Data1);
    /* GetInterface adds to the internal reference count for this object.
       Two faces, SAME classic vtable order (26100 kept it), two
       eras of the GUID:
       - C6E13340 (2026 GUID): 2026 quartz / 2026 builds only;
         classic players do not know this GUID.
       - 31EFAC30 (1999 GUID): classic players
         (VLC, MPC-BE) need this face to accept the pin as a capture
         pin (live QI trace 2026-11-25: MPC-BE gave up with "no
         capture pin" after E_NOINTERFACE here). The SAME GUID is
         IKsPropertySet in 26100, and 2026 quartz actively QIs it on
         pins (observed: Set/Get/QuerySupported calls; answering with
         a plain face corrupts the caller's KSPROPERTY / writes through
         a small ULONG Id as a pointer -> AV, 2026-11-25 phase runs).
         The 1999 face therefore dispatches each slot on argument
         shape and turns 2026 KS calls into a safe no-op. */
    if (riid == IID_IAMStreamConfig)
        return GetInterface((IAMStreamConfig *)this, ppv);
    if (riid == IID_IAMStreamConfig_1999)
        return GetInterface((IAMStreamConfig1999 *)this, ppv);
    /* IAMVideoControl: 2026 GUID only. Do NOT also answer the classic
       1999/1996 IDs (F185FE76 / 36B73880): the 2026 quartz render
       pipeline actively QIs pins with those GUIDs for IAMPushSource /
       IMediaSeeking (live trace 2026-11-25, phase-2 run). Answering
       with the IAMVideoControl face lets a 2026 caller hit
       GetCameraControl through IMediaSeeking::GetAvailable and write a
       DWORD through a stale 0xFFFFFFFFFFFFFFFF pointer -> AV.
       Classic players lose IAMVideoControl (VLC streamed fine without
       it; MPC-BE never probed for it). */
    if (riid == IID_IAMVideoControl)
        return GetInterface((IAMVideoControl *)this, ppv);
    /* IAMVideoProcAmp: handled FIRST in this function (see top);
       nothing to do here. */
    /* Strict: unknown riids get an honest E_NOINTERFACE. (The 2026-11-23
       "verification QI" leniency was removed: answering a foreign riid
       with the IUnknown face lets a caller drive vtable slots past the
       3-slot IUnknown array into the adjacent face's methods - the
       refcount desync that destroyed the filter inside AddFilter.) */
    HRESULT hr = CSourceStream::NonDelegatingQueryInterface(riid, ppv);
    Yc76Log("pin QI hr=0x%08X", (unsigned)hr);
    return hr;
}

STDMETHODIMP_(ULONG) Yc76Pin::NonDelegatingAddRef()
{
    return CSourceStream::NonDelegatingAddRef();
}

STDMETHODIMP_(ULONG) Yc76Pin::NonDelegatingRelease()
{
    return CSourceStream::NonDelegatingRelease();
}

/* --------------------------------------------------------------------------
 * Helpers
 * -------------------------------------------------------------------------- */

HRESULT Yc76Pin::FindModeForFormat(uint8_t *pModeIndex) const
{
    if (!pModeIndex) return E_POINTER;

    /* Several modes share the same (width, actual_height) - 160x136 is
       modes 2 AND 3. Prefer the validated default (mode 3, priv 0x0A):
       the 120-row 160-wide variants (modes 0/1/4) are not 16x16-block
       aligned and produce a distorted image. For non-default sizes the
       first matching mode wins (176x144 -> 5), with one exception:
       320x240 has two priv variants (0x05 = idx 10, 0x06 = idx 11).
       Verified 2026-12-10 on raw captures: priv 0x05 delivers chroma as
       vertical hue columns (chroma-edge/luma-edge correlation 0.04),
       priv 0x06 delivers natural chroma (correlation 0.62, same as the
       validated 160x136 reference at 0.61). Prefer priv 0x06. */
    int firstMatch = -1;
    for (int i = 0; i < (int)YC76_NUM_MODES; i++) {
        if (yc76_modes[i].width == m_width && yc76_modes[i].actual_height == m_height) {
            if (yc76_modes[i].priv == 0x06) {
                *pModeIndex = (uint8_t)i;
                return S_OK;
            }
            if (i == (int)YC76_DEFAULT_MODE) {
                *pModeIndex = (uint8_t)i;
                return S_OK;
            }
            if (firstMatch < 0) firstMatch = i;
        }
    }
    if (firstMatch >= 0) {
        *pModeIndex = (uint8_t)firstMatch;
        return S_OK;
    }

    /* fall back to the default mode */
    *pModeIndex = (uint8_t)YC76_DEFAULT_MODE;
    return E_FAIL;
}

/* ========================================================================
 * Yc76SourceFilter Implementation
 * ======================================================================== */

CUnknown * WINAPI Yc76SourceFilter::CreateInstance(LPUNKNOWN pUnk, HRESULT *phr)
{
    CUnknown *pUnkRet = new(std::nothrow) Yc76SourceFilter(pUnk, phr);
    if (!pUnkRet) *phr = E_OUTOFMEMORY;
    return pUnkRet;
}

Yc76SourceFilter::Yc76SourceFilter(LPUNKNOWN pUnk, HRESULT *phr) :
    CSource(NAME("Intel YC76 Digital Color Camera"), pUnk, CLSID_Yc76SourceFilter),
    m_pPin(NULL)
{
    Yc76Log("filter ctor enter");
    /* The CSourceStream constructor registers the pin with the filter via
       CSource::AddPin().  The pin must be deleted by CSource::~CSource() */
    m_pPin = new(std::nothrow) Yc76Pin(phr, this);
    if (!m_pPin) {
        *phr = E_OUTOFMEMORY;
    }
    Yc76Log("filter ctor done phr=0x%08X", (unsigned)*phr);
}

Yc76SourceFilter::~Yc76SourceFilter()
{
    /* DIAGNOSTIC: the filter is being destroyed mid-test WITHOUT its
     * CUnknown refcount ever hitting 0 (no [bc] CUnknown::Release->0
     * line in the trace). Dump the stack to identify the deleter. */
    ::fprintf(stderr, "[bc] ~Yc76SourceFilter this=%p\n", (void*)this);
    {
        void *stack[24];
        unsigned int n = CaptureStackBackTrace(0, 24, stack, NULL);
        HMODULE mods2[256];
        DWORD cb2 = 0;
        {
            /* alias through function pointers to the psapi.dll exports */
            static HMODULE hPsapi = LoadLibraryA("psapi.dll");
            static BOOL (WINAPI *pEPM)(HANDLE, HMODULE *, DWORD, LPDWORD) =
                (BOOL (WINAPI *)(HANDLE, HMODULE *, DWORD, LPDWORD))
                GetProcAddress(hPsapi, "EnumProcessModules");
            static BOOL (WINAPI *pGBN)(HANDLE, HMODULE, LPSTR, DWORD) =
                (BOOL (WINAPI *)(HANDLE, HMODULE, LPSTR, DWORD))
                GetProcAddress(hPsapi, "GetModuleBaseNameA");
            if (pEPM)
                pEPM(GetCurrentProcess(), mods2, sizeof(mods2), &cb2);
            for (unsigned int i = 0; i < n; i++) {
                const UINT8 *a = (const UINT8 *)stack[i];
                HMODULE best = NULL;
                for (DWORD m = 0; m < cb2 / sizeof(HMODULE); m++) {
                    if ((const UINT8 *)mods2[m] <= a &&
                        (!best || (const UINT8 *)mods2[m] >
                                 (const UINT8 *)best))
                        best = mods2[m];
                }
                if (best && pGBN) {
                    char name[256] = {0};
                    pGBN(GetCurrentProcess(), best, name, sizeof(name));
                    ::fprintf(stderr, "[bc]   ~Yc76 #%u %s+0x%lx\n", i,
                              name, (unsigned long)(a -
                              (const UINT8 *)best));
                } else {
                    ::fprintf(stderr, "[bc]   ~Yc76 #%u %p (?mod)\n", i,
                              stack[i]);
                }
            }
        }
    }
    /* The base class deletes the pins (and calls ~CSourceStream, which
       removes each pin from the filter).  ~Yc76Pin runs in that deletion. */
    m_pPin = NULL;
}

STDMETHODIMP Yc76SourceFilter::Set(REFGUID guidPropSet, DWORD dwPropID,
    LPVOID pInstanceData, DWORD cbInstanceData,
    LPVOID pPropData, DWORD cbPropData)
{
    UNREFERENCED_PARAMETER(guidPropSet);
    UNREFERENCED_PARAMETER(dwPropID);
    UNREFERENCED_PARAMETER(pInstanceData);
    UNREFERENCED_PARAMETER(cbInstanceData);
    UNREFERENCED_PARAMETER(pPropData);
    UNREFERENCED_PARAMETER(cbPropData);
    return E_PROP_SET_UNSUPPORTED;
}

STDMETHODIMP Yc76SourceFilter::Get(REFGUID guidPropSet, DWORD dwPropID,
    LPVOID pInstanceData, DWORD cbInstanceData,
    LPVOID pPropData, DWORD cbPropData, DWORD *pcbReturned)
{
    UNREFERENCED_PARAMETER(guidPropSet);
    UNREFERENCED_PARAMETER(dwPropID);
    UNREFERENCED_PARAMETER(pInstanceData);
    UNREFERENCED_PARAMETER(cbInstanceData);
    UNREFERENCED_PARAMETER(pPropData);
    UNREFERENCED_PARAMETER(cbPropData);
    UNREFERENCED_PARAMETER(pcbReturned);
    return E_PROP_ID_UNSUPPORTED;
}

STDMETHODIMP Yc76SourceFilter::QuerySupported(REFGUID guidPropSet,
    DWORD dwPropID, DWORD *pTypeSupport)
{
    UNREFERENCED_PARAMETER(guidPropSet);
    UNREFERENCED_PARAMETER(dwPropID);
    if (pTypeSupport) *pTypeSupport = 0;
    return E_PROP_SET_UNSUPPORTED;
}

/* --------------------------------------------------------------------------
 * IAMVideoDevice (classic capture metadata for third-party players)
 *
 * DUAL-ERA FACE. The GUID 37D84F60-42CB-11CE-8135-00AA004BB851 means two
 * different things in the same process:
 *   - classic players (MPC-BE, old VLC builds): IAMVideoDevice, 1999 vtable
 *   - the 2026 system moniker (26100 ole32, running INSIDE the player):
 *     IPersistPropertyBag (ocidl.h), whose InitNew/Load/Save land in our
 *     slots 3/4/5. Observed 2026-11-25: the moniker QIs this face and
 *     calls Save (slot 5) with (IPropertyBag*, 0, 0); a failed answer
 *     makes BindToObject fail and the player reports "type not supported".
 *
 * Slots 3/4/5 therefore dispatch on argument shape:
 *   slot 3: writable buffer in RCX -> classic GetCapabilities,
 *           otherwise 2026 InitNew() -> S_OK
 *   slot 4: RCX is a live COM object (vtable probe) -> 2026 Load -> S_OK,
 *           otherwise classic GetNumberOfCaptureFormats
 *   slot 5: RCX a small index (< formats) -> classic GetCaptureFormat,
 *           otherwise 2026 Save(IPropertyBag*,...) -> S_OK
 *
 * Every write target is validated with VirtualQuery first, so a 2026
 * caller with foreign/garbage arguments can at worst get S_OK, never a
 * crash.
 * -------------------------------------------------------------------------- */

/* True if p points at a live COM object: its first 8 bytes are a vtable
 * pointer into committed, readable memory. (A vtable lives in .rdata =
 * PAGE_READONLY, NOT executable - checking the execute bit here would
 * reject every real object.) Distinguishes a 2026 IPropertyBag
 * (Load/Save arg) from a classic plain buffer, whose first 8 bytes are
 * almost never a pointer into committed memory. Never dereferences the
 * vtable itself. */
static bool Yc76LooksLikeComObject(const void *p)
{
    if ((uintptr_t)p < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(p, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD prot = mbi.Protect & 0xFF;
    if (prot == PAGE_NOACCESS || (prot & PAGE_GUARD)) return false;
    const void *vt = *(const void * const *)p;   /* vtable slot 0 */
    if ((uintptr_t)vt < 0x10000) return false;
    MEMORY_BASIC_INFORMATION vmbi;
    if (VirtualQuery(vt, &vmbi, sizeof(vmbi)) != sizeof(vmbi)) return false;
    if (vmbi.State != MEM_COMMIT) return false;
    const DWORD vprot = vmbi.Protect & 0xFF;
    return vprot != PAGE_NOACCESS && !(vprot & PAGE_GUARD);
}

STDMETHODIMP Yc76SourceFilter::GetCapabilities(YC76_VIDEOCAPS *pCap)
{
    Yc76Log("iamvideodevice GetCapabilities pCap=%p\n", (void *)pCap);
    /* Dual-era slot 3: 2026 IPersistPropertyBag::InitNew() arrives with no
       argument (pCap = garbage). Only write into a genuinely writable
       buffer; otherwise answer as InitNew. */
    if (!Yc76PointerIsWritable(pCap))
    {
        Yc76Log("iamvideodevice slot3: no writable buffer -> 2026 InitNew -> S_OK\n");
        return S_OK;
    }

    ZeroMemory(pCap, sizeof(*pCap));
    const char name[] = "Intel YC76 Digital Color Camera";
    strncpy_s(pCap->szDriver, sizeof(pCap->szDriver), name, sizeof(name) - 1);
    strncpy_s(pCap->szDesc,   sizeof(pCap->szDesc),   name, sizeof(name) - 1);
    pCap->wDriverVersion[0] = L'1';
    pCap->wDriverVersion[1] = L'.';
    pCap->wDriverVersion[2] = L'0';
    pCap->wMaxVideoWidth  = YC76_RESOLUTIONS[YC76_NUM_RESOLUTIONS - 1].width;
    pCap->wMaxVideoHeight = YC76_RESOLUTIONS[YC76_NUM_RESOLUTIONS - 1].height;
    pCap->wMinVideoWidth  = YC76_RESOLUTIONS[0].width;
    pCap->wMinVideoHeight = YC76_RESOLUTIONS[0].height;
    pCap->vPortCount = 1;
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::GetNumberOfCaptureFormats(int *piFormats)
{
    Yc76Log("iamvideodevice GetNumberOfCaptureFormats piFormats=%p\n", (void *)piFormats);
    /* Dual-era slot 4: 2026 IPersistPropertyBag::Load(IPropertyBag*,
       IErrorLog*) arrives with a live COM object in piFormats. A classic
       caller passes a plain int buffer (no vtable). */
    if (Yc76LooksLikeComObject(piFormats))
    {
        Yc76Log("iamvideodevice slot4: COM object in RCX -> 2026 Load -> S_OK no-op\n");
        return S_OK;
    }
    if (!Yc76PointerIsWritable(piFormats))
    {
        Yc76Log("iamvideodevice slot4: not writable -> S_OK no-op\n");
        return S_OK;
    }
    *piFormats = YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS;
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::GetCaptureFormat(int iFormat, YC76_CAPFORMAT *pFormat)
{
    int resIndex, fmtIndex;

    Yc76Log("iamvideodevice GetCaptureFormat iFormat=%d pFormat=%p\n", iFormat, (void *)pFormat);
    /* Dual-era slot 5: 2026 IPersistPropertyBag::Save(IPropertyBag*, BOOL,
       BOOL) arrives with a bag pointer in iFormat and fClearDir(0) in
       pFormat. A classic format index is always < resolutions*formats (6).
       Observed 2026-11-25: the system moniker calls exactly this slot
       (iFormat=0xC8C04868, pFormat=NULL) and treats any non-S_OK as a
       failed BindToObject. */
    if ((unsigned int)iFormat >=
        (unsigned int)(YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS))
    {
        Yc76Log("iamvideodevice slot5: large RCX=%p -> 2026 Save -> S_OK no-op\n",
                (void *)iFormat);
        return S_OK;
    }
    if (!pFormat) return E_POINTER;
    if (iFormat < 0 || iFormat >= YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS)
        return E_INVALIDARG;

    resIndex = iFormat / YC76_NUM_FORMATS;
    fmtIndex = iFormat % YC76_NUM_FORMATS;
    yc76_resolution_t res = YC76_RESOLUTIONS[resIndex];

    ZeroMemory(pFormat, sizeof(*pFormat));
    pFormat->fccType = (fmtIndex == YC76_FORMAT_YV12)
        ? MAKEFOURCC('Y', 'V', '1', '2')
        : MAKEFOURCC('Y', 'U', 'Y', '2');
    pFormat->wResWidth  = res.width;
    pFormat->wResHeight = res.height;
    pFormat->wMinWidth  = res.width;
    pFormat->wMaxWidth  = res.width;
    pFormat->wMinHeight = res.height;
    pFormat->wMaxHeight = res.height;
    pFormat->dwMinFPSGeneration = 1000 / res.fps;
    pFormat->dwMaxFPSGeneration = 1000 / res.fps;
    pFormat->wAvgTimePerFrame   = 1000 / res.fps;
    pFormat->dwMaxDataRate = 0;
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::SetCaptureFormat(int iFormat, LPCSTR sFormat)
{
    int resIndex, fmtIndex;

    Yc76Log("iamvideodevice SetCaptureFormat iFormat=%d sFormat=%p\n", iFormat, (void *)sFormat);
    UNREFERENCED_PARAMETER(sFormat);
    if (iFormat < 0 || iFormat >= YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS)
        return E_INVALIDARG;

    resIndex = iFormat / YC76_NUM_FORMATS;
    fmtIndex = iFormat % YC76_NUM_FORMATS;

    return m_pPin->SelectFormat(resIndex, fmtIndex);
}

STDMETHODIMP Yc76SourceFilter::GetCaptureSizes(int iFormat, YC76_CAPSIZE *pSize)
{
    Yc76Log("iamvideodevice GetCaptureSizes iFormat=%d pSize=%p\n", iFormat, (void *)pSize);
    if (!pSize) return E_POINTER;
    if (iFormat < 0 || iFormat >= YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS)
        return E_INVALIDARG;

    yc76_resolution_t res = YC76_RESOLUTIONS[iFormat / YC76_NUM_FORMATS];
    pSize->wMaxVideoWidth  = res.width;
    pSize->wMaxVideoHeight = res.height;
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::GetPreviewResolution(LPCSTR sDevice, LPSTR pName)
{
    Yc76Log("iamvideodevice GetPreviewResolution sDevice=%p pName=%p\n", (void *)sDevice, (void *)pName);
    UNREFERENCED_PARAMETER(sDevice);
    if (!pName) return E_POINTER;

    sprintf_s(pName, 32, "%dx%d",
              m_pPin->CurrentWidth(), m_pPin->CurrentHeight());
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::SetPreviewScale(LPCSTR sDevice, BOOL fScale)
{
    Yc76Log("iamvideodevice SetPreviewScale sDevice=%p fScale=%d\n", (void *)sDevice, (int)fScale);
    UNREFERENCED_PARAMETER(sDevice);
    UNREFERENCED_PARAMETER(fScale);
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::SetPreviewWindow(LPCSTR sDevice, HWND hWnd)
{
    Yc76Log("iamvideodevice SetPreviewWindow sDevice=%p hWnd=%p\n", (void *)sDevice, (void *)hWnd);
    UNREFERENCED_PARAMETER(sDevice);
    UNREFERENCED_PARAMETER(hWnd);
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::GetCaptureSetup(LPCSTR sDevice, CAPSTATUS *pStatus)
{
    Yc76Log("iamvideodevice GetCaptureSetup sDevice=%p pStatus=%p\n", (void *)sDevice, (void *)pStatus);
    UNREFERENCED_PARAMETER(sDevice);
    if (!pStatus) return E_POINTER;

    ZeroMemory(pStatus, sizeof(*pStatus));
    pStatus->uiImageWidth  = m_pPin->CurrentWidth();
    pStatus->uiImageHeight = m_pPin->CurrentHeight();
    return S_OK;
}

STDMETHODIMP Yc76SourceFilter::SetCaptureSetup(LPCSTR sDevice, CAPSTATUS *pStatus)
{
    /* E_NOTIMPL, deliberately: in the 26100 world this GUID is
       IPersistPropertyBag, whose ReadMultiple lands in this slot with
       a PROPPROPERTY array as pStatus. Writing into that buffer would
       corrupt a 2026 caller; the classic setter has no real backing
       here anyway (preview state is not implemented). */
    Yc76Log("iamvideodevice SetCaptureSetup sDevice=%p pStatus=%p\n", (void *)sDevice, (void *)pStatus);
    UNREFERENCED_PARAMETER(sDevice);
    UNREFERENCED_PARAMETER(pStatus);
    return E_NOTIMPL;
}

STDMETHODIMP Yc76SourceFilter::GetVideoPinName(LPCSTR sDevice, LPSTR pName, int cchName)
{
    Yc76Log("iamvideodevice GetVideoPinName sDevice=%p pName=%p cchName=%d\n", (void *)sDevice, (void *)pName, cchName);
    UNREFERENCED_PARAMETER(sDevice);
    if (!pName || cchName <= 0) return E_POINTER;

    const char pinName[] = "Video Output";
    strncpy_s(pName, (size_t)cchName, pinName, sizeof(pinName) - 1);
    return S_OK;
}

/* --------------------------------------------------------------------------
 * IAMVideoProcAmp (filter face) - delegates to the pin, which owns the
 * USB device. Some players QI the camera controls on the filter instead
 * of the pin.
 * -------------------------------------------------------------------------- */

STDMETHODIMP Yc76SourceFilter::GetRange(long Property, long *pMin, long *pMax,
                                         long *pSteppingDelta, long *pDefault,
                                         long *pCapsFlags)
{
    return m_pPin->GetRange(Property, pMin, pMax, pSteppingDelta, pDefault, pCapsFlags);
}

STDMETHODIMP Yc76SourceFilter::Set(long Property, long lValue, long Flags)
{
    return m_pPin->Set(Property, lValue, Flags);
}

STDMETHODIMP Yc76SourceFilter::Get(long Property, long *lValue, long *Flags)
{
    return m_pPin->Get(Property, lValue, Flags);
}

STDMETHODIMP Yc76SourceFilter::NonDelegatingQueryInterface(REFIID riid, __deref_out void **ppv)
{
    /* IAMVideoProcAmp (C6E13360): handled FIRST, before any call, for
       the same /GL-image reason as the pin QI (see there). */
    if (riid.Data1 == 0xc6e13360 && riid.Data2 == 0x30ac && riid.Data3 == 0x11d0 &&
        riid.Data4[0] == 0xa1 && riid.Data4[1] == 0x8c && riid.Data4[2] == 0x00 &&
        riid.Data4[3] == 0xa0 && riid.Data4[4] == 0xc9 && riid.Data4[5] == 0x11 &&
        riid.Data4[6] == 0x89 && riid.Data4[7] == 0x56)
    {
        Yc76Log("filter QI: procamp literal match");
        return GetInterface((IAMVideoProcAmp *)this, ppv);
    }
    Yc76LogGuid("filter QI riid", riid);
    /* The 2026 System32 quartz graph manager AddFilters with a QI trio:
       IBaseFilter, the 1996-generation IAMFilterMiscFlags ID
       (8E1C39A1-DE53-11CF-...) and the KS IKsPropertySet ID
       (F90A6130-B658-11D2-...) - live trace 2026-11-25. Answer both
       generations with the real faces (identical vtable layouts). */
    if (riid == IID_IAMFilterMiscFlags ||
        riid == IID_IAMFilterMiscFlags_1996)
        return GetInterface((IAMFilterMiscFlags *)this, ppv);
    if (riid == IID_IKsPropertySet ||
        riid == IID_IKsPropertySet_KS)
        return GetInterface((IKsPropertySet *)this, ppv);
    /* Classic capture metadata interface; the 26100 SDK no longer
       defines it (its GUID was reassigned to IPersistPropertyBag).
       Classic third-party players QI it on capture filters
       (live QI trace 2026-11-25). */
    if (riid == IID_IAMVideoDevice)
        return GetInterface((IAMVideoDevice *)this, ppv);
    /* IAMVideoProcAmp: handled FIRST in this function (see top). */

    /* Strict: unknown riids get an honest E_NOINTERFACE. */
    HRESULT hr = CSource::NonDelegatingQueryInterface(riid, ppv);
    Yc76Log("filter QI hr=0x%08X", (unsigned)hr);
    return hr;
}

STDMETHODIMP_(ULONG) Yc76SourceFilter::NonDelegatingAddRef()
{
    return CSource::NonDelegatingAddRef();
}

STDMETHODIMP_(ULONG) Yc76SourceFilter::NonDelegatingRelease()
{
    return CSource::NonDelegatingRelease();
}