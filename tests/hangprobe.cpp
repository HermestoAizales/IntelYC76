/* hangprobe.cpp - Repro harness for the MPC-BE device-open hang (Modus B).
 *
 * Mimics MPC-BE's capture-open path that loads fgproxy:
 *   1. (optional, "preloaded") LoadLibrary quartz.dll - exactly the state
 *      MPC-BE is in after device enumeration (ICreateDevEnum ->
 *      CLSID_SystemDeviceEnum -> quartz.dll is resident).
 *   2. CoCreateInstance(CLSID_FilterGraph = E436EBB3-...) - COM loads
 *      fgproxy.dll -> DllMain -> PrimeQuartz() runs UNDER THE LOADER LOCK
 *      and (because quartz is resident) does a direct DGCO+CreateInstance
 *      into quartz BEFORE any Log() call. That is the hang suspect.
 *   3. QI IGraphBuilder (exercises the face after activation returned).
 *
 * The work runs on a worker thread; the main thread waits with a timeout.
 * On timeout it logs the last completed step, writes a full minidump (all
 * thread stacks) and TerminateProcess - so a deadlock inside fgproxy's
 * DllMain is captured instead of hanging this session.
 *
 * Usage: hangprobe.exe [preloaded|clean] [timeoutMs]
 *   preloaded : LoadLibrary quartz.dll first (MPC-BE-like)   [default: clean]
 * Exit 0 = worker finished, 2 = worker HUNG (see hangprobe.log/.dmp).
 */
#include <windows.h>
#include <objbase.h>
#include <minidumpapiset.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* CLSID_FilterGraph (legacy, "the players' CLSID" -> ERA_2002 face) */
static const CLSID CLSID_FilterGraph =
    { 0xe436ebb3, 0x524f, 0x11ce,
      { 0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 } };
/* IID_IUnknown */
static const IID IID_IUnknown =
    { 0x00000000, 0x0000, 0x0000,
      { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
/* this system's IGraphBuilder (56a868a9-0ad4-11ce-b03a-0020af0ba770) */
static const IID IID_IGraphBuilder =
    { 0x56a868a9, 0x0ad4, 0x11ce,
      { 0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 } };

static HANDLE g_hLog = INVALID_HANDLE_VALUE;
static void PLog(const char *fmt, ...)
{
    char buf[1400];
    SYSTEMTIME st;
    va_list ap;
    int n;
    size_t len;
    GetLocalTime(&st);
    n = _snprintf_s(buf, sizeof buf, _TRUNCATE,
        "[%02u:%02u:%02u.%03u pid=%lu tid=%lu] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
        (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId());
    if (n < 0) n = 0;
    va_start(ap, fmt);
    _vsnprintf_s(buf + n, sizeof buf - n, _TRUNCATE, fmt, ap);
    va_end(ap);
    len = strlen(buf);
    if (len + 1 < sizeof buf) { buf[len] = '\n'; buf[len + 1] = 0; }
    if (g_hLog != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(g_hLog, buf, (DWORD)strlen(buf), &w, NULL);
        FlushFileBuffers(g_hLog);
    }
    printf("%s", buf);
}

typedef struct { int preload; } Ctx;

static DWORD WINAPI Worker(LPVOID pv)
{
    Ctx *c = (Ctx *)pv;
    HRESULT hr;
    PLog("worker: enter (preload=%d)\n", c->preload);
    PLog("worker: CoInitializeEx(STA)\n");
    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    PLog("worker: CoInitializeEx hr=0x%08X\n", (unsigned)hr);

    if (c->preload) {
        HMODULE hq;
        PLog("worker: LoadLibraryW(quartz.dll)  [mimics MPC-BE device enumeration]\n");
        hq = LoadLibraryW(L"quartz.dll");
        PLog("worker: quartz.dll hq=%p\n", (void *)hq);
    }

    PLog("worker: CoCreateInstance(CLSID_FilterGraph, IID_IUnknown)  [loads fgproxy.dll -> DllMain -> PrimeQuartz under loader lock]\n");
    {
        IUnknown *pUnk = NULL;
        hr = CoCreateInstance(CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER,
                              IID_IUnknown, (void **)&pUnk);
        PLog("worker: CoCreateInstance RETURNED hr=0x%08X pUnk=%p\n",
             (unsigned)hr, (void *)pUnk);

        if (SUCCEEDED(hr) && pUnk) {
            void *pGB = NULL;
            HRESULT hr2;
            PLog("worker: QI IGraphBuilder\n");
            hr2 = pUnk->QueryInterface(IID_IGraphBuilder, &pGB);
            PLog("worker: QI IGraphBuilder hr=0x%08X pGB=%p\n",
                 (unsigned)hr2, pGB);
            if (pGB) ((IUnknown *)pGB)->Release();
            pUnk->Release();
            PLog("worker: released\n");
        }
    }
    PLog("worker: DONE\n");
    CoUninitialize();
    return 0;
}

typedef BOOL (WINAPI *MiniDumpWriteDumpFn)(
    HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
    PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
    PMINIDUMP_CALLBACK_INFORMATION);

int main(int argc, char **argv)
{
    int preload = 0;
    int timeoutMs = 15000;
    Ctx c;
    HMODULE hDbg;
    MiniDumpWriteDumpFn pMDWD = NULL;
    HANDLE hT;
    DWORD w;

    if (argc > 1 && strcmp(argv[1], "preloaded") == 0) preload = 1;
    if (argc > 2) timeoutMs = atoi(argv[2]);
    c.preload = preload;

    g_hLog = CreateFileA(
        "C:\\Users\\hesa\\AppData\\Local\\Temp\\opencode\\hangprobe.log",
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    PLog("=== hangprobe start (preload=%d timeout=%d) ===\n", preload, timeoutMs);

    /* Preload dbghelp so the watchdog can write a minidump WITHOUT needing
     * the loader lock (the hung worker may hold it). */
    hDbg = LoadLibraryA("dbghelp.dll");
    if (hDbg)
        pMDWD = (MiniDumpWriteDumpFn)(void *)GetProcAddress(hDbg, "MiniDumpWriteDump");
    PLog("hangprobe: dbghelp=%p MiniDumpWriteDump=%p\n", (void *)hDbg, (void *)pMDWD);

    hT = CreateThread(NULL, 0, Worker, &c, 0, NULL);
    if (!hT) { PLog("hangprobe: CreateThread failed (%lu)\n", GetLastError()); return 1; }

    w = WaitForSingleObject(hT, (DWORD)timeoutMs);
    if (w == WAIT_TIMEOUT) {
        PLog("!!! TIMEOUT after %d ms: worker HUNG. The last 'worker:' step above is where it is stuck.\n", timeoutMs);
        if (pMDWD) {
            const char *dmp = "C:\\Users\\hesa\\AppData\\Local\\Temp\\opencode\\hangprobe.dmp";
            HANDLE hD = CreateFileA(dmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, NULL);
            if (hD != INVALID_HANDLE_VALUE) {
                BOOL ok;
                PLog("hangprobe: writing minidump %s ...\n", dmp);
                ok = pMDWD(GetCurrentProcess(), GetCurrentProcessId(), hD,
                           (MINIDUMP_TYPE)(MiniDumpWithFullMemory |
                                           MiniDumpWithHandleData |
                                           MiniDumpWithUnloadedModules),
                           NULL, NULL, NULL);
                PLog("hangprobe: minidump ok=%lu err=%lu\n", (unsigned)ok, GetLastError());
                CloseHandle(hD);
            } else {
                PLog("hangprobe: minidump CreateFile failed (%lu)\n", GetLastError());
            }
        }
        PLog("=== hangprobe end (HUNG) ===\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        TerminateProcess(GetCurrentProcess(), 2);
        return 2; /* not reached */
    }
    PLog("hangprobe: worker finished (wait obj=%lu)\n", w);
    PLog("=== hangprobe end ===\n");
    if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
    return (w == WAIT_OBJECT_0) ? 0 : 1;
}
