/**
 * smoke_dll.cpp - Smoke test for yc76filter.dll
 *
 * Verifies the built DirectShow filter DLL end-to-end:
 *   1. LoadLibrary succeeds (DLL is present and loadable)
 *   2. All four DLL entry points are exported
 *   3. DllGetClassObject(CLSID_Yc76SourceFilter) returns S_OK + IClassFactory
 *   4. IClassFactory::CreateInstance(IID_IUnknown) constructs the filter object
 *   5. IUnknown AddRef/Release works on the created filter object
 *   6. DllCanUnloadNow() is callable
 *
 * Usage: smoke_test.exe [path-to-yc76filter.dll]
 * Exit code 0 = PASS, 1 = FAIL
 *
 * Does NOT require the camera hardware; construction is hardware-free.
 * Deliberately does NOT register the DLL (DllRegisterServer is not called,
 * to avoid mutating the system registry from a test).
 */

#include <windows.h>
#include <objbase.h>
#include <stdio.h>

/* CLSID {E35D8B60-1B4C-4E8A-9B2F-7C3A1D5E6F8A} - must match dshow/Yc76Guids.h */
static const CLSID CLSID_Yc76Filter = {
    0xe35d8b60, 0x1b4c, 0x4e8a, { 0x9b, 0x2f, 0x7c, 0x3a, 0x1d, 0x5e, 0x6f, 0x8a }
};

typedef HRESULT (STDAPICALLTYPE *PFN_DLLGetClassObject)(REFCLSID, REFIID, LPVOID *);
typedef HRESULT (STDAPICALLTYPE *PFN_DllCanUnloadNow)(void);
typedef HRESULT (STDAPICALLTYPE *PFN_DllRegisterServer)(void);
typedef HRESULT (STDAPICALLTYPE *PFN_DllUnregisterServer)(void);

static ULONG g_failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { \
        printf("  [PASS] %s\n", msg); \
    } else { \
        printf("  [FAIL] %s\n", msg); \
        g_failures++; \
    } \
} while (0);

int wmain(int argc, wchar_t **argv)
{
    const wchar_t *dllPath = (argc >= 2) ? argv[1]
        : L"build\\Release\\yc76filter.dll";

    printf("Loading DLL: %ls\n", dllPath);

    HMODULE hDll = LoadLibraryExW(dllPath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    CHECK(hDll != NULL, "LoadLibrary succeeds");
    if (!hDll) {
        printf("  (error %lu)\n", GetLastError());
        return 1;
    }

    PFN_DLLGetClassObject pDllGetClassObject =
        (PFN_DLLGetClassObject)GetProcAddress(hDll, "DllGetClassObject");
    PFN_DllCanUnloadNow pDllCanUnloadNow =
        (PFN_DllCanUnloadNow)GetProcAddress(hDll, "DllCanUnloadNow");
    PFN_DllRegisterServer pDllRegisterServer =
        (PFN_DllRegisterServer)GetProcAddress(hDll, "DllRegisterServer");
    PFN_DllUnregisterServer pDllUnregisterServer =
        (PFN_DllUnregisterServer)GetProcAddress(hDll, "DllUnregisterServer");

    CHECK(pDllGetClassObject != NULL, "DllGetClassObject exported");
    CHECK(pDllCanUnloadNow != NULL, "DllCanUnloadNow exported");
    CHECK(pDllRegisterServer != NULL, "DllRegisterServer exported");
    CHECK(pDllUnregisterServer != NULL, "DllUnregisterServer exported");

    if (!pDllGetClassObject || !pDllCanUnloadNow || !pDllRegisterServer || !pDllUnregisterServer) {
        FreeLibrary(hDll);
        return 1;
    }

    /* 4. DllGetClassObject for the filter CLSID */
    IUnknown *pFactoryUnknown = NULL;
    HRESULT hr = pDllGetClassObject(CLSID_Yc76Filter, IID_IClassFactory, (LPVOID *)&pFactoryUnknown);
    CHECK(SUCCEEDED(hr), "DllGetClassObject returns S_OK");
    CHECK(pFactoryUnknown != NULL, "IClassFactory pointer returned");

    IUnknown *pFilter = NULL;

    if (pFactoryUnknown) {
        /* Per the DirectShow class-factory pattern (same as yc76 dllsetup.cpp),
           the returned pointer already implements IClassFactory. */
        IClassFactory *pFactory = reinterpret_cast<IClassFactory *>(pFactoryUnknown);

        hr = pFactory->CreateInstance(NULL, IID_IUnknown, (LPVOID *)&pFilter);
        CHECK(SUCCEEDED(hr), "IClassFactory::CreateInstance(IID_IUnknown) succeeds");
        CHECK(pFilter != NULL, "filter object pointer returned");

        pFactory->Release();
    }

    if (pFilter) {
        /* The consumer owns exactly one reference from CreateInstance. */
        ULONG refsAfterAddRef = pFilter->AddRef();
        CHECK(refsAfterAddRef == 2, "IUnknown::AddRef works on filter object");
        pFilter->Release();  /* drops the test's reference back to 1 */
        pFilter->Release();  /* drops the caller's reference: object destroyed */
    }

    /* 6. DllCanUnloadNow (clean state expected after all objects released) */
    hr = pDllCanUnloadNow();
    printf("  [INFO] DllCanUnloadNow() = 0x%08lx\n", hr);
    CHECK(hr == S_OK || hr == S_FALSE, "DllCanUnloadNow() callable");

    FreeLibrary(hDll);

    printf("\n%s: %lu check(s) failed\n",
           g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
