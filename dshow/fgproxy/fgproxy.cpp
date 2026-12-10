/* fgproxy.dll - CLSID_FilterGraph shim for this system.
 *
 * Why this DLL exists
 * -------------------
 * The quartz.dll in System32 on this machine is a 1996/1999-era
 * DirectShow runtime:
 *   - it registers the legacy "Filter Graph" CLSID
 *     {E436EBB3-524F-11CE-9F53-0020AF0BA770}, not the documented
 *     CLSID_FilterGraph {56A86893-DED8-4C95-83EB-07607B37C736};
 *   - its graph manager implements the 1999 ABI:
 *       IFilterGraph  = 8 methods (incl. ConnectDirect)
 *       IGraphBuilder = 7 more (Connect, Render, RenderFile,
 *                        AddSourceFilter, SetLogFile, Abort,
 *                        ShouldOperationContinue)
 *     and has NO IFindPin, NO IGraphBuilder2, NO FindPin on
 *     IGraphBuilder (all 2000-SDK additions).
 * Modern capture apps (VLC, MPC-BE) are built against 2002+ headers
 * and require IGraphBuilder2 (ConnectDirect) / IFindPin.
 *
 * What this DLL does
 * ------------------
 * It is registered (per-user, HKCU) for BOTH graph manager CLSIDs:
 *   - 56A86893 (documented CLSID_FilterGraph): the 1999 face, for
 *     1999-ABI clients (this project's own 1999-baseclass tools);
 *   - E436EBB3 (the "Filter Graph" CLSID the players' strmiids use):
 *     the 2002+ face, for 2002+-ABI clients (VLC, MPC-BE).
 *
 * The 1999 face presents the 1999 IGraphBuilder layout (15 methods)
 * and forwards every method to the real quartz graph at 1999
 * offsets. The 2002+ face presents the 2002+ layout (22-method
 * IGraphBuilder: SetFilterGraph=3, GetFilterGraph=4, AddFilter=5,
 * ... FindUnconnected=16, FindPin=17, Connect=18) and TRANSLATES:
 * each 2002+ slot forwards to the quartz graph at the corresponding
 * 1999 slot; SetFilterGraph/GetFilterGraph are synthesized;
 * FindUnconnected/FindPin are synthesized by manual filter/pin
 * enumeration (the 1996 quartz has no IFindPin). It also carries
 * 2002+-layout IFindPin / IGraphBuilder2 / IMediaFilter faces (the
 * 1999 IMediaFilter is IPersist-based with Run=9, the 2002+ one is
 * IUnknown-based with Run=5).
 *
 * DllGetClassObject returns an IClassFactory whose CreateInstance
 * builds the era-appropriate WRAPPER object. The real quartz graph
 * is created LAZILY at first use, by calling quartz.dll's
 * DllGetClassObject DIRECTLY (bypassing both the 1996 combase
 * activation path - whose post-construction phase crashes on the
 * raw quartz object: quartz+0x18d88, verified 2026-11-23 - and the
 * registry, which would now route E436EBB3 back into this DLL).
 * Every other interface (IMediaControl, IClock, IQueueCommand,
 * IMediaEvent, ...) forwards QueryInterface to the quartz graph's
 * own faces.
 *
 * Self-contained: deliberately does NOT include <windows.h> - the SDK
 * combaseapi.h declares DllGetClassObject/DllCanUnloadNow with
 * dllimport and C++ linkage, which conflicts with plain COM export
 * definitions (C2375 / LNK4104). Only the few kernel/COM functions
 * used here are declared by hand. The 1999 interface layouts below
 * mirror dshow/ds99.h exactly (verified against this runtime).
 */
#include <string.h>
#include <wchar.h>
#include <stdio.h>
#include <stdarg.h>
#include <atomic>

typedef long LONG;
typedef int BOOL;
typedef unsigned long DWORD;
typedef unsigned long ULONG;
typedef long HRESULT;
typedef long long REFERENCE_TIME;
typedef unsigned long long DWORD_PTR;
typedef void *LPVOID;
typedef void *HMODULE;
typedef void *HINSTANCE;
typedef void *HANDLE;

/* Minimal SYSTEMTIME mirror (no windows.h in this file; layout is the
 * documented Win32 one: eight USHORTs). Used by the enhanced Log(). */
typedef struct _FGSYSTEMTIME {
    unsigned short wYear;
    unsigned short wMonth;
    unsigned short wDayOfWeek;
    unsigned short wDay;
    unsigned short wHour;
    unsigned short wMinute;
    unsigned short wSecond;
    unsigned short wMilliseconds;
} SYSTEMTIME;

#ifndef TRUE
#define TRUE 1
#endif

/* File-API constants for the enhanced Log() (values per winbase.h). */
#ifndef FILE_SHARE_READ
#define FILE_SHARE_READ    0x00000001L
#endif
#ifndef FILE_SHARE_WRITE
#define FILE_SHARE_WRITE   0x00000002L
#endif
#ifndef FILE_SHARE_DELETE
#define FILE_SHARE_DELETE  0x00000004L
#endif
#ifndef FILE_APPEND_DATA
#define FILE_APPEND_DATA   0x00000004L
#endif
#ifndef OPEN_ALWAYS
#define OPEN_ALWAYS        2
#endif
#ifndef FILE_ATTRIBUTE_NORMAL
#define FILE_ATTRIBUTE_NORMAL 0x00000080L
#endif
#ifndef INVALID_HANDLE_VALUE
#define INVALID_HANDLE_VALUE ((HANDLE)(DWORD_PTR)-1)
#endif

typedef struct _FGGUID {
    DWORD Data1;
    unsigned short Data2;
    unsigned short Data3;
    unsigned char Data4[8];
} FGGUID;

typedef FGGUID CLSID;
typedef FGGUID IID;
#define REFCLSID const CLSID &
#define REFIID const IID &
#define STDAPICALLTYPE __stdcall
#define STDMETHODCALLTYPE __stdcall

#define S_OK  ((HRESULT)0)
#define S_FALSE ((HRESULT)1)
#define E_FAIL ((HRESULT)0x80004005L)
#define E_NOINTERFACE ((HRESULT)0x80004002L)
#define E_NOTIMPL ((HRESULT)0x80004001L)
#define E_POINTER ((HRESULT)0x80004003L)
#define E_INVALIDARG ((HRESULT)0x80070057L)
#define CLASS_E_CLASSNOTAVAILABLE ((HRESULT)0x80040111L)
#define CLASS_E_NOAGGREGATION ((HRESULT)0x80040163L)
#define VFW_E_NOT_FOUND ((HRESULT)0x80040005L)
#define REGDB_E_CLASSNOTREG ((HRESULT)0x80040154L)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)

#define DLL_PROCESS_ATTACH 1
#define CLSCTX_INPROC_SERVER 1L

extern "C" {
HMODULE STDAPICALLTYPE LoadLibraryExW(const wchar_t *, HMODULE, DWORD);
HMODULE STDAPICALLTYPE GetModuleHandleW(const wchar_t *);
void *STDAPICALLTYPE GetProcAddress(HMODULE, const char *);
BOOL STDAPICALLTYPE FreeLibrary(HMODULE);
HRESULT STDAPICALLTYPE CoCreateInstance(const FGGUID *, LPVOID, DWORD,
                                       const FGGUID *, LPVOID *);
LPVOID STDAPICALLTYPE CoTaskMemAlloc(DWORD cb);
void   STDAPICALLTYPE CoTaskMemFree(LPVOID);
/* Logging/file-API + time declarations for the enhanced Log() below.
 * CloseHandle matches the later identical declaration (x64: calling
 * convention is uniform, redundant re-declaration is legal). */
void STDAPICALLTYPE GetLocalTime(SYSTEMTIME *);
unsigned long STDAPICALLTYPE GetCurrentProcessId(void);
unsigned long STDAPICALLTYPE GetCurrentThreadId(void);
/* Sleep: kernel32 (MSVC default lib; the link line names only
 * ole32.lib but kernel32 is implicit) - takes NO loader lock, so
 * the DllMain-time Log() retry backoff below stays legal. */
void STDAPICALLTYPE Sleep(DWORD);
HANDLE STDAPICALLTYPE CreateFileW(const wchar_t *, DWORD, DWORD,
                                  LPVOID, DWORD, DWORD, HANDLE);
int STDAPICALLTYPE WriteFile(HANDLE, const void *, DWORD, DWORD *, LPVOID);
int STDAPICALLTYPE FlushFileBuffers(HANDLE);
int CloseHandle(void *h);
DWORD STDAPICALLTYPE GetLastError(void);
}

/* ------------------------------- GUIDs ------------------------------ */

static const FGGUID IID_IUnknown =
    {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
/* This system's 1996-era COM passes this variant (Data1 = 1) to
 * DllGetClassObject when the caller asked for IID_IUnknown
 * (verified by logging, 2026-11-23). Treat it as IUnknown. */
static const FGGUID IID_IUnknownLocal =
    {0x00000001, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
/* The 1996 runtime increments riid Data1 during activation (the outer
 * request for IID_IUnknown arrives at DllGetClassObject with Data1=1,
 * verified by logging). A nested CoCreateInstance made while an outer
 * activation is in flight therefore presents a further-shifted Data1
 * to the quartz factory, which rejects it (E_NOINTERFACE, verified
 * 2026-11-23). Pre-decrementing Data1 by one cancels the shift for
 * both +1 and +2 depth variants: the factory then sees 0 or 1, both
 * of which it accepts (raw-dgco probe). */
static const FGGUID IID_IUnknownUnshifted =
    {0xFFFFFFFF, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
/* This 1996 COM's post-activation verification QI may arrive with
 * a stale/zeroed riid buffer; a fully zeroed GUID is never a valid
 * interface, so it is safe to answer it with the IUnknown face. */
static const FGGUID IID_AllZero = {0x00000000, 0x0000, 0x0000,
                                   {0, 0, 0, 0, 0, 0, 0, 0}};
static const FGGUID IID_IFilterGraph =
    {0x56a8689f, 0x0ad4, 0x11ce, {0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
static const FGGUID IID_IGraphBuilder =
    {0x56a868a9, 0x0ad4, 0x11ce, {0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
/* This system's 1996 quartz implements IGraphBuilder under the
 * Data1+1 "shifted" IID (verified 2026-11-23: the legacy shim
 * forwarded the shifted riid and quartz accepted it, while the
 * documented IID is rejected with E_NOINTERFACE). */
static const FGGUID IID_IGraphBuilderShifted =
    {0x56a868aa, 0x0ad4, 0x11ce, {0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
static const FGGUID IID_IGraphBuilder2 =
    {0xb33ee9bb, 0x1f50, 0x11d0, {0x8e, 0x9d, 0x00, 0xaa, 0x00, 0xc1, 0x00, 0x00}};
static const FGGUID IID_IFindPin =
    {0x49d7eb88, 0x76fb, 0x4a78, {0xaa, 0x5e, 0xdc, 0x8e, 0x81, 0x6b, 0xf8, 0xe6}};
static const FGGUID IID_IMediaFilter =
    {0x56a86899, 0x0ad4, 0x11ce, {0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
static const FGGUID IID_IMediaControl =
    {0x56a86892, 0xded8, 0x4c95, {0x83, 0xeb, 0x07, 0x60, 0x7b, 0x37, 0xc7, 0x36}};
/* The documented 0AD4-generation IMediaControl IID (control.h) - what
 * 2002+-ABI clients (VLC, MPC-BE) QI with. Verified 2026-12-10:
 * player_path_test's QI for 56A868B1-0ad4 missed the DED8-only match
 * above, fell into the quartz-forward path and, the 2002 face being
 * self-contained (no quartz graph), returned E_NOINTERFACE. Both IIDs
 * must map to the same FACE_MC. */
static const FGGUID IID_IMediaControlStd =
    {0x56a868b1, 0x0ad4, 0x11ce, {0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
/* IClassFactory. The 1996 COM ALWAYS calls DllGetClassObject with
 * this riid (Data1=1), then calls IClassFactory::CreateInstance
 * (vtable slot 3) on the returned object - the standard inproc
 * activation protocol. The Data1=1 that arrived at
 * DllGetClassObject was earlier misread as a "shifted
 * IID_IUnknown"; it is in fact a genuine IClassFactory request.
 * Returning the graph object directly made COM's CreateInstance
 * call land on the object's slot 3 (AddFilter), which never set
 * *ppv -> the read-from-NULL crash in combase.dll+0x10033e. */
static const FGGUID IID_IClassFactory =
    {0x00000001, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

/* documented CLSID_FilterGraph (registered for this proxy) */
static const CLSID CLSID_FGModern =
    {0x56a86893, 0xded8, 0x4c95, {0x83, 0xeb, 0x07, 0x60, 0x7b, 0x37, 0xc7, 0x36}};
/* legacy "Filter Graph" - what this system's quartz implements */
static const CLSID CLSID_FGLegacy =
    {0xe436ebb3, 0x524f, 0x11ce, {0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
/* Media-type GUIDs as Yc76Filter.dll emits them: the filter is
 * compiled against the Windows 10 SDK 10.0.26100 shared/uuids.h, whose
 * 'vids' / 'YUY2' / 'YV12' / FORMAT_VideoInfo are the WM-variant values
 * (verified 2026-11-24: lenient 1996-era receivers - the Null Renderer
 * - accept exactly these; phase 0 succeeded with them). The STRICT
 * 1996-era receivers (the 1996 VideoRenderer) compare against the
 * classic values below instead and reject the WM variants with
 * VFW_E_NO_ACCEPTABLE_TYPES (0x80040207 in 1999 numbering - the
 * phase-2 failure). Connect pre-negotiation therefore tries the WM
 * variant first and re-proposes the classic one on type rejection. */
static const FGGUID GUID_MEDIATYPE_Video =
    {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const FGGUID GUID_MEDIASUBTYPE_YUY2 =
    {0x32595559, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const FGGUID GUID_MEDIASUBTYPE_YV12 =
    {0x32315659, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const FGGUID GUID_FORMAT_VideoInfo =
    {0x05589f80, 0xc356, 0x11ce, {0xbf, 0x01, 0x00, 0xaa, 0x00, 0x55, 0x59, 0x5a}};
/* Classic 1996/1999-era media-type GUIDs - the values the 1996
 * VideoRenderer was compiled against. Only the 'vids' major type and
 * the YUY2/YV12 subtypes differ between eras; FORMAT_VideoInfo is
 * identical in both. */
static const FGGUID GUID_MEDIATYPE_Video1996 =
    {0x73647669, 0x3031, 0x11d1, {0x8b, 0x42, 0x00, 0xa0, 0xc9, 0x11, 0xce, 0x86}};
static const FGGUID GUID_MEDIASUBTYPE_YUY2_1996 =
    {0x00000031, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const FGGUID GUID_MEDIASUBTYPE_YV12_1996 =
    {0x00000032, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
/* Classic (era-stable 1996/1999/2002) memory-pin IIDs. The 1999
 * filters on this machine are compiled against the 10.0 SDK
 * strmiids.lib, whose IID_IMemInputPin / IID_IMemOutputPin members are
 * zero-filled (verified 2026-11-24: linked probe prints GUID_NULL, raw
 * byte scan of the lib finds no classic values), so their pin
 * NonDelegatingQueryInterface matches ONLY a fully zeroed riid - the
 * same zeroed riids the 1996 layer itself sends. 2002-native pins
 * (the player's own render pins) answer the classic values. The
 * allocator commit therefore tries both on each pin. */
static const FGGUID IID_IMemInputPinClassic =
    {0x62be59b0, 0x653a, 0x11d0, {0xbd, 0x9b, 0x00, 0xa0, 0xc9, 0x11, 0xce, 0x26}};
static const FGGUID IID_IMemOutputPinClassic =
    {0x62be59b1, 0x653a, 0x11d0, {0xbd, 0x9b, 0x00, 0xa0, 0xc9, 0x11, 0xce, 0x26}};

static int GuidEq(const FGGUID *a, const FGGUID *b)
{
    return memcmp(a, b, sizeof(FGGUID)) == 0;
}

/* The riid buffer this system's 1996-era COM hands to
 * DllGetClassObject is NOT stable: Data1 behaves like a live
 * counter/flag and is modified during activation (verified by
 * logging: byte-identical at entry, memcmp mismatch moments
 * later). Only Data2/Data3/Data4 are stable, so match the
 * IUnknown family on those. The C000-0000-0000-000000000046
 * tail plus zero Data2/Data3 uniquely identifies that family
 * (IDispatch & friends have Data2 = 0x204xx). */
/* This 1996-era COM increments Data1 of the riid it passes to
 * DllGetClassObject (verified: an IID_IUnknown request arrived as
 * 00000001-...-C000-...-46). Every interface check must therefore
 * accept both the documented IID and its Data1+1 variant. */
static int GuidEqLoose(const FGGUID *got, const FGGUID *known)
{
    FGGUID v;
    if (GuidEq(got, known))
        return 1;
    memcpy(&v, known, sizeof(FGGUID));
    v.Data1++;
    return GuidEq(got, &v);
}

static int IsIUnknownFamily(const FGGUID *g)
{
    return g->Data2 == 0 && g->Data3 == 0 &&
        g->Data4[0] == 0xc0 &&
        g->Data4[1] == 0x00 && g->Data4[2] == 0x00 &&
        g->Data4[3] == 0x00 && g->Data4[4] == 0x00 &&
        g->Data4[5] == 0x00 && g->Data4[6] == 0x00 &&
        g->Data4[7] == 0x46;
}

/* ------------------------- debug logging ----------------------------
 * Enhanced 2026-12-10 (MPC-BE hang hunt): every line now carries a
 * local-time ms stamp plus PID and TID, so the shared cross-process
 * log can finally be attributed unambiguously (the old stamp-less
 * format interleaved lines from several processes and left the
 * 14:24:36 hang window unattributable). One vsnprintf into a stack
 * buffer, ONE WriteFile per line under FILE_APPEND_DATA (the OS
 * appends atomically per write), FlushFileBuffers so the last lines
 * survive a hang/kill of the process, and DllMain-safe: CreateFileW /
 * WriteFile / GetLocalTime / *ProcessId / *ThreadId do not load DLLs
 * and never take the loader lock, so calling this from PrimeQuartz
 * under the loader lock stays legal. */
/* DIAGNOSTIC (2026-12-10, hanghunt round 3): robust raw tracer.
 * The old per-call CreateFileW+WriteFile was flaky INSIDE the DLL: a
 * hangprobe preloaded run created the trace file mid-activation but
 * lost EVERY marker line except the final DllMain-DETACH one - even
 * though an isolated console test of the identical write pattern
 * accumulates fine. So the loss is contextual (loader-lock-at-load /
 * transient AV holds on the open), not a code bug. New design:
 *   - every line is FIRST appended to a static in-memory buffer (no
 *     I/O => 100% loader-lock safe, nothing is ever dropped),
 *   - one cached file handle is (re)opened lazily with small retries
 *     and reused for all writes,
 *   - the un-flushed tail is pushed on every line (best effort), so a
 *     hang still leaves the pre-hang trace on disk.
 * A monotonic sequence number + a pid/tid header make the trace
 * self-describing and unambiguous. */
static char   g_traceBuf[16384];
static int    g_traceLen  = 0;   /* valid bytes in buffer         */
static int    g_traceDone = 0;   /* bytes already pushed to file  */
static HANDLE g_traceH    = INVALID_HANDLE_VALUE;
static long   g_traceSeq  = 0;

/* manual unsigned decimal (no CRT printf - loader-lock safe) */
static int EmitULong(char *b, int i, unsigned long u)
{
    char tmp[24];
    int t = 0;
    if (u == 0)
        tmp[t++] = '0';
    while (u != 0 && t < 20) {
        tmp[t++] = (char)('0' + (int)(u % 10UL));
        u /= 10UL;
    }
    while (t > 0 && i < 200)
        b[i++] = tmp[--t];
    return i;
}

static void TraceRaw(const char *s, int len);

static void TraceEnsureHeader(void)
{
    static int done = 0;
    char b[128];
    int i = 0;
    if (done)
        return;
    done = 1;
    b[i++] = '='; b[i++] = '='; b[i++] = ' ';
    b[i++] = 'p'; b[i++] = 'i'; b[i++] = 'd'; b[i++] = '=';
    i = EmitULong(b, i, (unsigned long)GetCurrentProcessId());
    b[i++] = ' ';
    b[i++] = 't'; b[i++] = 'i'; b[i++] = 'd'; b[i++] = '=';
    i = EmitULong(b, i, (unsigned long)GetCurrentThreadId());
    b[i++] = '\n';
    TraceRaw(b, i);
}

static void TraceFlushTail(void)
{
    if (g_traceDone >= g_traceLen)
        return;
    if (g_traceH == INVALID_HANDLE_VALUE) {
        int attempt;
        static const int bo[3] = { 0, 2, 10 };
        for (attempt = 0; attempt < 3; attempt++) {
            g_traceH = CreateFileW(
                L"C:\\Users\\hesa\\AppData\\Local\\Temp\\opencode\\fgproxy_trace.log",
                FILE_APPEND_DATA,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (g_traceH != INVALID_HANDLE_VALUE)
                break;
            if (attempt < 2)
                Sleep(bo[attempt]);
        }
        if (g_traceH == INVALID_HANDLE_VALUE)
            return; /* stays buffered; retried on the next line */
    }
    DWORD dw;
    if (WriteFile(g_traceH, g_traceBuf + g_traceDone,
                  (DWORD)(g_traceLen - g_traceDone), &dw, NULL)) {
        FlushFileBuffers(g_traceH);
        g_traceDone = g_traceLen;
    }
    /* write failed: keep g_traceDone, the buffer retains the data */
}

static void TraceRaw(const char *s, int len)
{
    TraceEnsureHeader();
    if (g_traceLen + len <= (int)sizeof(g_traceBuf)) {
        memcpy(g_traceBuf + g_traceLen, s, (size_t)len);
        g_traceLen += len;
    }
    TraceFlushTail();
}

/* keep the old name so Log()'s diagnostic calls keep working */
static void LogDiagRaw(const char *s, int len)
{
    TraceRaw(s, len);
}

static void Mark(const char *s)
{
    char b[320];
    int i = 0;
    long n = ++g_traceSeq;
    int sl;
    b[i++] = '#';
    i = EmitULong(b, i, (unsigned long)n);
    b[i++] = ' ';
    sl = (int)strlen(s);
    if (i + sl < (int)sizeof(b)) {
        memcpy(b + i, s, (size_t)sl);
        i += sl;
    }
    TraceRaw(b, i);
}

/* Marker with a decimal long appended (manual itoa - no CRT
 * formatting, safe even where _snprintf_s might misbehave). */
static void MarkNum(const char *s, long v)
{
    char b[320];
    int i = 0;
    long n = ++g_traceSeq;
    b[i++] = '#';
    i = EmitULong(b, i, (unsigned long)n);
    b[i++] = ' ';
    while (*s != 0 && i < 200)
        b[i++] = *s++;
    if (v < 0) {
        b[i++] = '-';
        i = EmitULong(b, i, (unsigned long)(-(v + 1)) + 1UL);
    } else {
        i = EmitULong(b, i, (unsigned long)v);
    }
    b[i++] = '\n';
    TraceRaw(b, i);
}

static void Log(const char *fmt, ...)
{
    char buf[2048];
    char diag[256];
    int n, dn;
    SYSTEMTIME st;
    va_list ap;

    GetLocalTime(&st);
    n = _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        "[fgproxy %02u:%02u:%02u.%03u pid=%lu tid=%lu] ",
        (unsigned)st.wHour, (unsigned)st.wMinute,
        (unsigned)st.wSecond, (unsigned)st.wMilliseconds,
        (unsigned long)GetCurrentProcessId(),
        (unsigned long)GetCurrentThreadId());
    if (n < 0) {
        LogDiagRaw("PREFIX_FAIL\n", 12);
        return;
    }
    va_start(ap, fmt);
    n += _vsnprintf_s(buf + n, sizeof(buf) - n, _TRUNCATE, fmt, ap);
    va_end(ap);
    if (n < 0) {
        LogDiagRaw("MSG_FAIL\n", 9);
        return;
    }

    /* Retry the open: a tailing viewer or AV scan can hold the file
     * for milliseconds (2026-12-10 hanghunt lost ~5 of 6 log lines to
     * exactly this; the 17:15 MPC-BE hang window lost EVERY line, so
     * the early failure left no trace at all). 6 attempts with growing
     * backoff (~620 ms worst case) - Sleep takes no loader lock, so
     * this stays DllMain-safe. */
    HANDLE h = INVALID_HANDLE_VALUE;
    int attempt;
    static const int backoff_ms[] = { 5, 15, 50, 150, 400 };
    for (attempt = 0; attempt < 6; attempt++) {
        h = CreateFileW(
            L"C:\\Users\\hesa\\AppData\\Local\\Temp\\opencode\\fgproxy.log",
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE)
            break;
        if (attempt < 5)
            Sleep(backoff_ms[attempt]);
    }
    if (h == INVALID_HANDLE_VALUE) {
        LogDiagRaw("OPEN_FAIL\n", 10);
        return; /* still blind on this line, but rare */
    }
    DWORD written = 0;
    BOOL wok = WriteFile(h, buf, (DWORD)n, &written, NULL);
    DWORD werr = GetLastError();
    FlushFileBuffers(h);
    CloseHandle(h);

    /* DIAGNOSTIC: record this call's outcome + the message head. */
    dn = _snprintf_s(diag, sizeof(diag), _TRUNCATE,
        "n=%d written=%lu wok=%d err=%lu fmt=[%.48s]\n",
        n, (unsigned long)written, (int)wok, (unsigned long)werr, fmt);
    if (dn > 0)
        LogDiagRaw(diag, dn);
}

static void LogGuid(const char *label, const FGGUID *g)
{
    const unsigned char *b = (const unsigned char *)g;
    char buf[96];
    int pos = 0;
    int i;
    for (i = 0; i < 16; i++)
        pos += sprintf(buf + pos, "%02x ", b[i]);
    Log("%s %s\n", label, buf);
}

/* --------------- 1999 ABI interfaces (mirror of ds99.h) ------------- */

struct IUnknown {
    virtual HRESULT QueryInterface(REFIID riid, void **ppv) = 0;
    virtual ULONG AddRef(void) = 0;
    virtual ULONG Release(void) = 0;
};

struct IStream;
struct IReferenceClock;

struct IPersist : IUnknown {
    virtual HRESULT GetClassID(FGGUID *) = 0;
    virtual HRESULT IsDirty(BOOL *) = 0;
    virtual HRESULT Load(IStream *) = 0;
    virtual HRESULT Save(IStream *, BOOL) = 0;
};

struct IMediaFilter : IPersist {
    virtual HRESULT Stop(void) = 0;
    virtual HRESULT Pause(void) = 0;
    virtual HRESULT Run(REFERENCE_TIME) = 0;
    virtual HRESULT GetState(DWORD, int *) = 0;
    virtual HRESULT SetSyncSource(IReferenceClock *) = 0;
    virtual HRESULT GetSyncSource(IReferenceClock **) = 0;
};

struct IBaseFilter : IMediaFilter {
    virtual HRESULT EnumPins(void **) = 0;              /* IEnumPins ** */
    virtual HRESULT FindPin(const wchar_t *, void **) = 0;
    virtual HRESULT QueryFilterInfo(void *) = 0;
    virtual HRESULT JoinFilterGraph(void *, const wchar_t *) = 0;
    virtual HRESULT QueryVendorInfo(wchar_t **) = 0;
};

struct IEnumPins : IUnknown {
    virtual HRESULT Next(ULONG, void **, ULONG *) = 0;  /* IPin ** */
    virtual HRESULT Skip(ULONG) = 0;
    virtual HRESULT Reset(void) = 0;
    virtual HRESULT Clone(void **) = 0;
};

struct IEnumFilters : IUnknown {
    virtual HRESULT Next(ULONG, void **, ULONG *) = 0;  /* IBaseFilter ** */
    virtual HRESULT Skip(ULONG) = 0;
    virtual HRESULT Reset(void) = 0;
    virtual HRESULT Clone(void **) = 0;
};

typedef enum {
    PINDIR_INPUT  = 0,
    PINDIR_OUTPUT = (PINDIR_INPUT + 1)
} PIN_DIRECTION;

/* 1999 x64 AM_MEDIA_TYPE layout - the layout Yc76Filter.dll and the
 * 1996-layer 2002 wrapper pins ACTUALLY use (verified 2026-11-24 by
 * disassembly + an offsetof layout probe): 88 bytes, with a 4-byte
 * gap before pUnk so cbFormat/pbFormat sit at 0x48/0x50. The 2002
 * SDK layout differs ONLY in the 0x28-0x3F region (ULONGLONG
 * lSampleSize, formattype @0x30) - see FGMT2002 below. The 2002
 * wrapper pins pass the pmt pointer STRAIGHT THROUGH to the 1999
 * pins (no translation; proven by the 0x4DE0 AV reading the caller's
 * exact stack address), so EVERY type that crosses into a pin
 * Connect must be in THIS layout. */
struct AM_MEDIA_TYPE {
    FGGUID  majortype;         /* 0x00 */
    FGGUID  mediatype;         /* 0x10 */
    long    bFixedSizeSamples; /* 0x20 */
    long    bVariableSize;     /* 0x24 */
    ULONG   lSampleSize;       /* 0x28 (4 bytes, 1999) */
    FGGUID  formattype;        /* 0x2C */
    void   *pUnk;              /* 0x40 (4 pad bytes at 0x3C) */
    ULONG   cbFormat;          /* 0x48 */
    void   *pbFormat;          /* 0x50 */
};                              /* 0x58 = 88 bytes */

/* VIDEOINFOHEADER in the LEGACY 10.0-SDK layout - exactly what
 * Yc76Filter.dll fills (verified 2026-11-24 by disassembly: biWidth
 * @ pbFormat+0x34): the 48-byte prefix (rcSource, rcTarget,
 * dwBitRate, dwBitErrorRate, AvgTimePerFrame) comes FIRST, then the
 * 40-byte BITMAPINFOHEADER. 88 bytes total. The MODERN 10.0-SDK
 * layout (BITMAPINFOHEADER first) is what the 2002-era clients use
 * in their own buffers - NOT the one the 1999 filter reads. */
struct FGVih {
    long          rcLeft, rcTop, rcRight, rcBottom; /* 0x00 rcSource */
    long          rtLeft, rtTop, rtRight, rtBottom; /* 0x10 rcTarget */
    DWORD         dwBitRate;                        /* 0x20 */
    DWORD         dwBitErrorRate;                   /* 0x24 */
    long long     AvgTimePerFrame;                  /* 0x28 */
    /* BITMAPINFOHEADER: */
    DWORD         biSize;                           /* 0x30 */
    long          biWidth;                          /* 0x34 */
    long          biHeight;                         /* 0x38 */
    unsigned short biPlanes;                        /* 0x3C */
    unsigned short biBitCount;                      /* 0x3E */
    DWORD         biCompression;                    /* 0x40 */
    DWORD         biSizeImage;                      /* 0x44 */
    DWORD         biXPelsPerMeter;                  /* 0x48 */
    DWORD         biYPelsPerMeter;                  /* 0x4C */
    DWORD         biClrUsed;                        /* 0x50 */
    DWORD         biClrImportant;                   /* 0x54 */
};                                                  /* 0x58 = 88 bytes */

/* 2002/10.0-SDK AM_MEDIA_TYPE layout, as a 2002+ client (VLC,
 * MPC-BE) writes it: 88 bytes, ULONGLONG lSampleSize @0x28,
 * formattype @0x30. Identical to struct AM_MEDIA_TYPE in every
 * field at/after 0x40 (pUnk/cbFormat/pbFormat). Used to translate
 * a client-proposed type at the 2002 face entry points before it
 * crosses into the 1999 pins (which understand only the layout
 * above). */
struct FGMT2002 {
    FGGUID  majortype;         /* 0x00 */
    FGGUID  mediatype;         /* 0x10 */
    long    bFixedSizeSamples; /* 0x20 */
    long    bVariableSize;     /* 0x24 */
    long long lSampleSize;     /* 0x28 (8 bytes, 2002) */
    FGGUID  formattype;        /* 0x30 */
    void   *pUnk;              /* 0x40 */
    ULONG   cbFormat;          /* 0x48 */
    void   *pbFormat;          /* 0x50 */
};                              /* 0x58 = 88 bytes */

/* 2002 client layout -> 1999 pin layout. Field-by-field; the
 * pbFormat block is SHARED (not copied) so ownership is unchanged. */
static void F26_Type2002to1999(const FGMT2002 *src, AM_MEDIA_TYPE *dst)
{
    dst->majortype         = src->majortype;
    dst->mediatype         = src->mediatype;
    dst->bFixedSizeSamples = src->bFixedSizeSamples;
    dst->bVariableSize     = src->bVariableSize;
    dst->lSampleSize       = (ULONG)src->lSampleSize;
    dst->formattype        = src->formattype;
    dst->pUnk              = src->pUnk;
    dst->cbFormat          = src->cbFormat;
    dst->pbFormat          = src->pbFormat;
}

/* Fallback media type: 160x136 YUY2 @ 15 fps - the YC76 filter's PIN
 * DEFAULT mode (Yc76Filter.h YC76_RESOLUTIONS[0]: 160x136@15; frame
 * 160*136*2 = 43520 bytes; AvgTimePerFrame = 10000000/15 = 666666).
 * The OLD fallback (320x240 @ ~30 fps) was the root cause of the
 * 0x8004022A open failures: Yc76Pin::CheckMediaType vetoes a FULLY
 * specified type whose dimensions differ from the pin's current mode
 * (Yc76Filter.cpp L1593-1598), and the pin runs 160x136 by default -
 * so every pre-negotiated full proposal died on the SOURCE side and
 * only the bare re-proposal rung rescued the connection. A bare
 * fallback would dodge the veto but leaves 2002-era receivers (which
 * require a format block) without a usable first proposal. Used only
 * when the partner filter exposes no media types via the 2002-ABI
 * GetMediaTypes. malloc-owned (this file's convention). */
static int F26_BuildFallbackYuy2(AM_MEDIA_TYPE *mt)
{
    FGVih *vih;
    memset(mt, 0, sizeof(*mt));
    mt->majortype = GUID_MEDIATYPE_Video;
    mt->mediatype = GUID_MEDIASUBTYPE_YUY2;
    mt->bFixedSizeSamples = 1;
    mt->bVariableSize = 0;
    mt->lSampleSize = 160 * 136 * 2;
    mt->formattype = GUID_FORMAT_VideoInfo;
    mt->cbFormat = sizeof(FGVih);
    mt->pbFormat = malloc(sizeof(FGVih));
    if (!mt->pbFormat)
        return 0;
    vih = (FGVih *)mt->pbFormat;
    memset(vih, 0, sizeof(*vih));
    vih->biSize = 40;
    vih->biWidth = 160;
    vih->biHeight = 136;
    vih->biPlanes = 1;
    vih->biBitCount = 16;
    vih->biCompression = 0x32595559; /* 'YUY2' */
    vih->biSizeImage = 160 * 136 * 2;
    vih->AvgTimePerFrame = 666666;   /* 10000000/15 = ~15 fps */
    return 1;
}

/* Release a media type whose struct + format block this file
 * malloc'ed. */
static void F26_FreeOwnType(AM_MEDIA_TYPE *mt)
{
    if (!mt)
        return;
    if (mt->pbFormat) {
        free(mt->pbFormat);
        mt->pbFormat = NULL;
    }
    mt->cbFormat = 0;
    memset(mt, 0, sizeof(*mt));
}

/* Deep-copy a media type (format block included) into a malloc-owned
 * struct; the source is left untouched. */
static int F26_CloneType(const AM_MEDIA_TYPE *src, AM_MEDIA_TYPE *dst)
{
    if (!src)
        return 0;
    *dst = *src;
    if (src->pbFormat && src->cbFormat) {
        dst->pbFormat = malloc(src->cbFormat);
        if (!dst->pbFormat) {
            dst->cbFormat = 0;
            return 0;
        }
        memcpy(dst->pbFormat, src->pbFormat, src->cbFormat);
    }
    return 1;
}

/* Release a media type handed out by an IEnumMediaTypes::Next: the
 * COM convention (1999 CEnumMediaTypes and 2002 alike) is that the
 * enumerator CoTaskMemAlloc'd both the struct and the format block. */
static void F26_FreeEnumType(AM_MEDIA_TYPE *mt)
{
    if (!mt)
        return;
    if (mt->pbFormat)
        CoTaskMemFree(mt->pbFormat);
    CoTaskMemFree(mt);
}

/* Type-rejection HRESULTs, BOTH constants in BOTH era numberings
 * (the original Vfwmsgs.h table, pre-renumbering):
 *   VFW_E_TYPE_NOT_ACCEPTED:      0x8004022A (1999) / 0x80040003 (2002)
 *   VFW_E_NO_ACCEPTABLE_TYPES:    0x80040207 (1999) / 0x8004001A (2002)
 * A failure with one of these means the RECEIVER's QueryAccept /
 * CheckMediaType rejected the proposed type (GUIDs and/or format
 * block) - the multi-rung re-proposal ladder in F26_ConnectDirect
 * handles exactly that. */
static int F26_IsTypeReject(HRESULT hr)
{
    return hr == (HRESULT)0x8004022A ||   /* TYPE_NOT_ACCEPTED 1999 */
           hr == (HRESULT)0x80040003 ||   /* TYPE_NOT_ACCEPTED 2002 */
           hr == (HRESULT)0x80040207 ||   /* NO_ACCEPTABLE_TYPES 1999 */
           hr == (HRESULT)0x8004001A;     /* NO_ACCEPTABLE_TYPES 2002 */
}

/* Rewrite the era-variant GUIDs of a media type in place: 10.0-SDK
 * WM variants -> classic 1996/1999 values. Only the major type and
 * the YUY2/YV12 subtypes differ between eras; the format block and
 * FORMAT_VideoInfo are untouched. Returns 1 if anything changed
 * (0 for non-video types, so the caller skips the retry). */
static int F26_RewriteToClassic(AM_MEDIA_TYPE *mt)
{
    int n = 0;
    if (GuidEq(&mt->majortype, &GUID_MEDIATYPE_Video)) {
        mt->majortype = GUID_MEDIATYPE_Video1996;
        n = 1;
    }
    if (GuidEq(&mt->mediatype, &GUID_MEDIASUBTYPE_YUY2)) {
        mt->mediatype = GUID_MEDIASUBTYPE_YUY2_1996;
        n = 1;
    }
    if (GuidEq(&mt->mediatype, &GUID_MEDIASUBTYPE_YV12)) {
        mt->mediatype = GUID_MEDIASUBTYPE_YV12_1996;
        n = 1;
    }
    return n;
}

typedef struct _FGPIN_INFO {
    IBaseFilter *pFilter;
    PIN_DIRECTION dir;
    wchar_t achName[128];
} FGPIN_INFO;

/* 1999: 15 methods */
struct IPin : IUnknown {
    virtual HRESULT Connect(IPin *, const AM_MEDIA_TYPE *) = 0;
    virtual HRESULT ReceiveConnection(IPin *, const AM_MEDIA_TYPE *) = 0;
    virtual HRESULT Disconnect(void) = 0;
    virtual HRESULT ConnectedTo(IPin **) = 0;
    virtual HRESULT ConnectionMediaType(AM_MEDIA_TYPE *) = 0;
    virtual HRESULT QueryPinInfo(FGPIN_INFO *) = 0;
    virtual HRESULT QueryDirection(PIN_DIRECTION *) = 0;
    virtual HRESULT QueryId(wchar_t **) = 0;
    virtual HRESULT QueryAccept(const AM_MEDIA_TYPE *) = 0;
    virtual HRESULT EnumMediaTypes(void **) = 0;
    virtual HRESULT QueryInternalConnections(IPin *, ULONG *) = 0;
    virtual HRESULT EndOfStream(void) = 0;
    virtual HRESULT BeginFlush(void) = 0;
    virtual HRESULT EndFlush(void) = 0;
    virtual HRESULT NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) = 0;
};

/* 1999: 8 methods (1995 had only the first 4) */
struct IFilterGraph99 : IUnknown {
    virtual HRESULT AddFilter(IBaseFilter *, const wchar_t *) = 0;
    virtual HRESULT RemoveFilter(IBaseFilter *) = 0;
    virtual HRESULT EnumFilters(IEnumFilters **) = 0;
    virtual HRESULT FindFilterByName(const wchar_t *, IBaseFilter **) = 0;
    virtual HRESULT ConnectDirect(IPin *, IPin *, const AM_MEDIA_TYPE *) = 0;
    virtual HRESULT Reconnect(IPin *) = 0;
    virtual HRESULT Disconnect(IPin *) = 0;
    virtual HRESULT SetDefaultSyncSource(void) = 0;
};

/* 1999: 7 methods (no FindPin - that is a 2000 addition) */
struct IGraphBuilder99 : IFilterGraph99 {
    virtual HRESULT Connect(IPin *, IPin *) = 0;
    virtual HRESULT Render(IPin *) = 0;
    virtual HRESULT RenderFile(const wchar_t *, const wchar_t *) = 0;
    virtual HRESULT AddSourceFilter(const wchar_t *, const wchar_t *,
                                    IBaseFilter **) = 0;
    virtual HRESULT SetLogFile(DWORD_PTR) = 0;
    virtual HRESULT Abort(void) = 0;
    virtual HRESULT ShouldOperationContinue(void) = 0;
};

/* ---------------- 2002+ ABI interfaces (the players' ABI) ---------- */
/* The players (VLC/MPC-BE) are built against 2002+ headers. The
 * STANDARD 2002 IGraphBuilder layout is IUnknown-based and has NO
 * SetFilterGraph/GetFilterGraph (those are IBaseFilter methods, not
 * IGraphBuilder methods) and NO 2-arg Connect:
 *   3 AddFilter  4 RemoveFilter  5 EnumFilters  6 FindFilterByName
 *   7 ConnectDirect  8 Reconnect  9 Disconnect  10 SetDefaultSyncSource
 *   11 SetLogFile  12 Abort  13 ShouldOperationContinue
 *   14 FindUnconnected  15 FindPin  16 FindPinByName
 *   17 RenderFile  18 RenderPosition  19 Render  20 AddSourceFilter
 * The 2002+ face vtables below are built to match THIS layout.
 * (The earlier non-standard layout with SetFilterGraph at slot 3 was
 * wrong: a real player's AddFilter(3) landed on our SetFilterGraph.
 * Fixed 2026-11-24.) */
struct IGraphBuilder2002 : IUnknown {
    virtual HRESULT AddFilter(IBaseFilter *, const wchar_t *) = 0;      /* 3 */
    virtual HRESULT RemoveFilter(IBaseFilter *) = 0;                    /* 4 */
    virtual HRESULT EnumFilters(IEnumFilters **) = 0;                  /* 5 */
    virtual HRESULT FindFilterByName(const wchar_t *,
                                     IBaseFilter **) = 0;              /* 6 */
    virtual HRESULT ConnectDirect(IPin *, IPin *,
                                  const AM_MEDIA_TYPE *) = 0;          /* 7 */
    virtual HRESULT Reconnect(IPin *) = 0;                             /* 8 */
    virtual HRESULT Disconnect(IPin *) = 0;                            /* 9 */
    virtual HRESULT SetDefaultSyncSource(void) = 0;                    /* 10 */
    virtual HRESULT SetLogFile(DWORD_PTR) = 0;                         /* 11 */
    virtual HRESULT Abort(void) = 0;                                   /* 12 */
    virtual HRESULT ShouldOperationContinue(void) = 0;                 /* 13 */
    virtual HRESULT FindUnconnected(PIN_DIRECTION, IPin **) = 0;       /* 14 */
    /* 15: the 5-arg CAUUID form (CAUUIDs passed as void*). */
    virtual HRESULT FindPin(void *pUnconnected, void *pPin,
                            IPin *pUnconnectedPin, PIN_DIRECTION,
                            IPin **) = 0;                              /* 15 */
    virtual HRESULT FindPinByName(const wchar_t *, PIN_DIRECTION,
                                  IPin **) = 0;                        /* 16 */
    virtual HRESULT RenderFile(const wchar_t *, const wchar_t *) = 0;  /* 17 */
    virtual HRESULT RenderPosition(const wchar_t *, const wchar_t *,
                                   const wchar_t *, double, double) = 0;/* 18 */
    virtual HRESULT Render(const wchar_t *) = 0;                       /* 19 */
    virtual HRESULT AddSourceFilter(const wchar_t *, const wchar_t *,
                                    IBaseFilter **) = 0;               /* 20 */
};
/* 2002+ IMediaFilter is IUnknown-based (the 1999 one above is
 * IPersist-based): Stop=3, Pause=4, Run=5, GetPrerollTimes=6,
 * GetState=7. Used to drive the client's filter objects. */
struct IMediaFilter2002 : IUnknown {
    virtual HRESULT Stop(void) = 0;                                    /* 3 */
    virtual HRESULT Pause(void) = 0;                                   /* 4 */
    virtual HRESULT Run(REFERENCE_TIME) = 0;                           /* 5 */
    virtual HRESULT GetPrerollTimes(ULONG *, ULONG *) = 0;             /* 6 */
    virtual HRESULT GetState(DWORD, int *) = 0;                        /* 7 */
};
/* 2002+ IEnumMediaTypes: 3=Clone 4=Next 5=Skip 6=Reset - identical in
 * 1999 and 2002. Used to pull the client's filter's first media type
 * for Connect pre-negotiation. */
struct IEnumMediaTypes2002 : IUnknown {
    virtual HRESULT Clone(IEnumMediaTypes2002 **) = 0;                 /* 3 */
    /* Next fills an ARRAY OF POINTERS: each slot receives a
     * CoTaskMemAlloc'd AM_MEDIA_TYPE (format block included, also
     * CoTaskMem). The caller CoTaskMemFrees the struct and the
     * format block. Declaring this as "AM_MEDIA_TYPE *" (a by-value
     * slot) makes Next write the allocation pointer into the first
     * 8 bytes of the caller's struct -> heap corruption
     * (verified 2026-11-24, phase-0 crash). */
    virtual HRESULT Next(ULONG, AM_MEDIA_TYPE **, ULONG *) = 0;        /* 4 */
    virtual HRESULT Skip(ULONG) = 0;                                  /* 5 */
    virtual HRESULT Reset(void) = 0;                                  /* 6 */
};
/* 2002+ IMemAllocator: 3=SetProperties 4=GetProperties 5=Commit
 * 6=Decommit 7=GetBuffer 8=ReleaseBuffer - identical in 1999 and 2002.
 * Only Commit/Decommit are called: the self-contained face has no
 * graph manager, so it commits the connection allocators itself on Run
 * (an uncommitted allocator keeps 0-byte buffers -> 0 samples
 * delivered; verified 2026-11-24). */
struct IMemAllocator2002 : IUnknown {
    virtual HRESULT SetProperties(void *) = 0;                         /* 3 */
    virtual HRESULT GetProperties(void *) = 0;                         /* 4 */
    virtual HRESULT Commit(void) = 0;                                  /* 5 */
    virtual HRESULT Decommit(void) = 0;                                /* 6 */
};
/* 2002+ IMemInputPin: 3=GetAllocator 4=GetProperties 5=SetProperties -
 * identical in 1999 and 2002. Only GetAllocator is called. */
struct IMemInputPin2002 : IUnknown {
    virtual HRESULT GetAllocator(IMemAllocator2002 **) = 0;            /* 3 */
};
/* 2002+ IMemOutputPin: 3=GetAllocator 4=RequireAllocator
 * 5=GetProperties 6=SetProperties - identical in 1999 and 2002. Only
 * GetAllocator is called. (A 1999 CBaseOutputPin has NO IMemOutputPin
 * face - on 1999 pins the QI is answered by the lenient Yc76Pin
 * fallback (S_OK + the pin itself) or fails outright; F26_TouchAllocator
 * detects the "pin answered with itself" case and skips it.) */
struct IMemOutputPin2002 : IUnknown {
    virtual HRESULT GetAllocator(IMemAllocator2002 **) = 0;            /* 3 */
};
/* 2002+ IBaseFilter is IUnknown-based (the 1999 one above is
 * IPersist-based): GetMediaTypes=8 (ENUM-style, unlike the 1999
 * array-style), GetPin=9, FindPin=10, QueryFilterInfo=11,
 * JoinFilterGraph=12, QueryVendorInfo=13. Used to discover pins and
 * media types on the client's filter objects. (IPin is NOT
 * ABI-identical between 1996 and 2002 - only slots 3/5/8/17 agree -
 * which is why the face uses the connection ledger, never ConnectedTo.) */
struct IBaseFilter2002 : IMediaFilter2002 {
    virtual HRESULT GetMediaTypes(IEnumMediaTypes2002 **) = 0;         /* 8 */
    virtual HRESULT GetPin(int, IPin **) = 0;                          /* 9 */
    virtual HRESULT FindPin(int, const FGGUID *, IPin **) = 0;        /* 10 */
    virtual HRESULT QueryFilterInfo(void *) = 0;                       /* 11 */
    virtual HRESULT JoinFilterGraph(void *, const wchar_t *) = 0;      /* 12 */
    virtual HRESULT QueryVendorInfo(wchar_t **) = 0;                   /* 13 */
};
/* 2002+ IMediaControl is IUnknown-based (the 1999 one above is
 * IPersist-based): Stop=3, Pause=4, Run=5, GetPosition=6,
 * SetPosition=7, GetDuration=8, GetRate=9, SetRate=10,
 * GetPositions=11, GetCurrentPosition=12, GetAvailable=13,
 * GetLength=14, GetRateRanges=15. Players QI the graph for this
 * (transport); the self-contained face answers it with the
 * client's filter objects + synthesized position/rate values. */
struct IMediaControl2002 : IUnknown {
    virtual HRESULT Stop(void) = 0;                                    /* 3 */
    virtual HRESULT Pause(void) = 0;                                   /* 4 */
    virtual HRESULT Run(REFERENCE_TIME) = 0;                           /* 5 */
    virtual HRESULT GetPosition(long long *) = 0;                      /* 6 */
    virtual HRESULT SetPosition(long long) = 0;                        /* 7 */
    virtual HRESULT GetDuration(long long *) = 0;                      /* 8 */
    virtual HRESULT GetRate(float *) = 0;                              /* 9 */
    virtual HRESULT SetRate(float) = 0;                                /* 10 */
    virtual HRESULT GetPositions(long long *, long long *) = 0;        /* 11 */
    virtual HRESULT GetCurrentPosition(long long *) = 0;               /* 12 */
    virtual HRESULT GetAvailable(long long *, long long *) = 0;        /* 13 */
    virtual HRESULT GetLength(long long *) = 0;                        /* 14 */
    virtual HRESULT GetRateRanges(float *, float *) = 0;               /* 15 */
};

/* ------------------------ dummy 1996 filter ------------------------- */
/* The 1996 runtime's post-construction phase calls AddFilter(NULL,
 * NULL) on every freshly activated graph, expects S_OK, and then
 * reads the "added filter" back from the 1996 CFilterGraph object
 * slots at +0xA8 (list head) / +0xB0 (tail) / +0xB8 (count),
 * relative to the pointer DllGetClassObject returned (fgdump2 diff
 * of a live quartz graph, 2026-11-23). The wrapper plants a valid
 * 1996-ABI IBaseFilter there so the read-back succeeds.
 *
 * The dummy must carry the full 1995 object header (+0 vtable,
 * +8 self pointer, +16 32-bit refcount, +24/+32 secondary vtables,
 * +40 zero, +44 wide name) because the 1996 runtime reads and
 * manipulates that header on every object it touches - a bare
 * 8-byte vtable stub read as a header crashed with 0xC0000005
 * (verified 2026-11-23). The refcount lives at +16; the vtable
 * AddRef/Release update it with a floor of 1 so the static object
 * is never freed. The vtable is padded to 32 slots (14 harmless
 * E_NOTIMPL stubs beyond the documented 18) in case the runtime
 * calls internal 1996 node slots. */
static HRESULT STDMETHODCALLTYPE d_NoImpl(void *s)
{ (void)s; Log("dummy: NoImpl\n"); return E_NOTIMPL; }

/* stable-byte (Data2/Data3/Data4) family checks - Data1 is the
 * 1996 runtime's live counter and must be ignored */
static int IsIBaseFilterFamily(const FGGUID *g)
{
    return g->Data2 == 0xcb91 && g->Data3 == 0x11d1 &&
        g->Data4[0] == 0x89 && g->Data4[1] == 0xee &&
        g->Data4[2] == 0x00 && g->Data4[3] == 0xa0 &&
        g->Data4[4] == 0xc9 && g->Data4[5] == 0x05 &&
        g->Data4[6] == 0x41 && g->Data4[7] == 0x2e;
}
static int IsIPersistFamily(const FGGUID *g)
{
    return g->Data2 == 0x0000 && g->Data3 == 0x0000 &&
        g->Data4[0] == 0xc0 && g->Data4[1] == 0x00 &&
        g->Data4[2] == 0x00 && g->Data4[3] == 0x00 &&
        g->Data4[4] == 0x00 && g->Data4[5] == 0x00 &&
        g->Data4[6] == 0x00 && g->Data4[7] == 0x46 &&
        g->Data1 == 0x000001e9;
}
static int IsIMediaFilterFamily(const FGGUID *g)
{
    return g->Data2 == 0x7dee && g->Data3 == 0x11cf &&
        g->Data4[0] == 0x8c && g->Data4[1] == 0x53 &&
        g->Data4[2] == 0x00 && g->Data4[3] == 0x80 &&
        g->Data4[4] == 0xc7 && g->Data4[5] == 0xcc &&
        g->Data4[6] == 0x50 && g->Data4[7] == 0x8a;
}

static ULONG STDMETHODCALLTYPE d_AddRef(void *s);

static HRESULT STDMETHODCALLTYPE d_QI(void *s, REFIID r, void **p)
{
    Log("dummy: QI\n");
    if (!p)
        return E_POINTER;
    *p = NULL;
    if (GuidEq(&r, &IID_IUnknown) || GuidEq(&r, &IID_IUnknownLocal) ||
        IsIUnknownFamily(&r) || IsIBaseFilterFamily(&r) ||
        IsIPersistFamily(&r) || IsIMediaFilterFamily(&r)) {
        *p = s;
        d_AddRef(s);
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE d_AddRef(void *s)
{
    long *rc = (long *)((char *)s + 16); /* 1995 header refcount */
    Log("dummy: AddRef rc=%ld\n", (long)*rc);
    if (*rc < 0x7FFFFFFF)
        (*rc)++;
    return (ULONG)*rc;
}
static ULONG STDMETHODCALLTYPE d_Release(void *s)
{
    long *rc = (long *)((char *)s + 16); /* 1995 header refcount */
    Log("dummy: Release rc=%ld\n", (long)*rc);
    /* static object: never freed, floor the count at 1 */
    if (*rc > 1)
        (*rc)--;
    return (ULONG)(*rc - 1);
}
static HRESULT STDMETHODCALLTYPE d_GetClassID(void *s, FGGUID *cls)
{
    (void)s;
    Log("dummy: GetClassID\n");
    if (!cls)
        return E_POINTER;
    *cls = CLSID_FGLegacy;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE d_IsDirty(void *s, BOOL *d)
{
    (void)s;
    Log("dummy: IsDirty\n");
    if (d)
        *d = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE d_Load(void *s, void *st)
{ (void)s; (void)st; Log("dummy: Load\n"); return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE d_Save(void *s, void *st, BOOL r)
{ (void)s; (void)st; (void)r; Log("dummy: Save\n"); return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE d_Stop(void *s)
{ (void)s; Log("dummy: Stop\n"); return S_OK; }
static HRESULT STDMETHODCALLTYPE d_Pause(void *s)
{ (void)s; Log("dummy: Pause\n"); return S_OK; }
static HRESULT STDMETHODCALLTYPE d_Run(void *s, REFERENCE_TIME t)
{ (void)s; (void)t; Log("dummy: Run\n"); return S_OK; }
static HRESULT STDMETHODCALLTYPE d_GetState(void *s, DWORD ms, int *st)
{ (void)s; (void)ms; Log("dummy: GetState\n");
  if (st) *st = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE d_SetSyncSource(void *s, void *clk)
{ (void)s; (void)clk; Log("dummy: SetSyncSource\n"); return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE d_GetSyncSource(void *s, void **clk)
{ (void)s; (void)clk; Log("dummy: GetSyncSource\n"); return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE d_EnumPins(void *s, void **pe)
{ (void)s; (void)pe; Log("dummy: EnumPins\n"); return VFW_E_NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE d_FindPin(void *s, const wchar_t *n, void **p)
{ (void)s; (void)n; (void)p; Log("dummy: FindPin\n"); return VFW_E_NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE d_QueryFilterInfo(void *s, void *fi)
{ (void)s; (void)fi; Log("dummy: QueryFilterInfo\n"); return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE d_JoinFilterGraph(void *s, void *fg,
                                                   const wchar_t *n)
{ (void)s; (void)fg; (void)n; Log("dummy: JoinFilterGraph\n");
  return S_OK; }
static HRESULT STDMETHODCALLTYPE d_QueryVendorInfo(void *s, wchar_t **vi)
{ (void)s; (void)vi; Log("dummy: QueryVendorInfo\n"); return E_NOTIMPL; }

/* 1996 IBaseFilter vtable: IUnknown(3) + IPersist(4) +
 * IMediaFilter(6) + IBaseFilter(5) = 18 slots, padded to 32 with
 * harmless E_NOTIMPL stubs (internal 1996 node slots) */
static void *s_dummyVtbl[32] = {
    (void *)&d_QI, (void *)&d_AddRef, (void *)&d_Release,
    (void *)&d_GetClassID, (void *)&d_IsDirty, (void *)&d_Load,
    (void *)&d_Save,
    (void *)&d_Stop, (void *)&d_Pause, (void *)&d_Run,
    (void *)&d_GetState, (void *)&d_SetSyncSource, (void *)&d_GetSyncSource,
    (void *)&d_EnumPins, (void *)&d_FindPin, (void *)&d_QueryFilterInfo,
    (void *)&d_JoinFilterGraph, (void *)&d_QueryVendorInfo,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl
};
/* full 1995 object header (see the section comment above) */
struct DummyFilter
{
    void *m_vtbl;            /* +0  */
    void *m_self;            /* +8  self pointer */
    long m_cRef;             /* +16 32-bit refcount */
    unsigned short m_w1;     /* +20 */
    unsigned short m_w2;     /* +22 */
    void *m_vtbl2;           /* +24 */
    void *m_vtbl3;           /* +32 */
    void *m_pad40;           /* +40 */
    wchar_t m_name[8];       /* +44 */
};
static struct DummyFilter s_dummyFilter = { s_dummyVtbl };

/* ------------------------ dummy 1996 pin ---------------------------- */
/* The 1996 runtime's post-construction phase probes a freshly
 * activated graph with FindUnconnected(OUT)/FindUnconnected(IN) and,
 * if the probe does NOT return S_OK + a valid IPin, it RELEASES the
 * wrapper (refcount -> 0) instead of handing it to the client - the
 * client is then left with a dangling pointer (verified 2026-11-24:
 * fgproxy.log refcount trace). The real quartz graph cannot exist at
 * probe time (the in-flight DGCO that would create it fails), so the
 * probe is answered with a synthetic 1996-ABI IPin - the same
 * "synthesize to satisfy the 1996 layer" pattern as the dummy filter
 * above and the synthetic SetFilterGraph. FindUnconnected/FindPin
 * return these dummies ONLY while no real graph exists (pUnk==NULL);
 * once the client's first real method lazily creates the quartz graph
 * (top-level), real pins are returned from it.
 *
 * The dummy carries the full 1995 object header (+0 vtable, +8 self,
 * +16 32-bit cRef, +20/+22 words, +24/+32 secondary vtables, +40
 * zero, +44 wide name) because the 1996 runtime reads and manipulates
 * that header on every object it touches. The refcount is floored at
 * 1 so the static object is never freed. One vtable serves both
 * directions; the per-object m_dir (past the header) selects the
 * reported direction. */
static int IsIPinFamily(const FGGUID *g)
{
    return g->Data2 == 0x0ad4 && g->Data3 == 0x11ce &&
        g->Data4[0] == 0xb0 && g->Data4[1] == 0x3a &&
        g->Data4[2] == 0x00 && g->Data4[3] == 0x20 &&
        g->Data4[4] == 0xaf && g->Data4[5] == 0x0b &&
        g->Data4[6] == 0xa7 && g->Data4[7] == 0x70;
}

/* full 1995 object header (see the section comment above); m_dir sits
 * just past the header and selects the reported direction. Defined
 * before the vtable because p_QueryDirection reads m_dir. */
struct DummyPin
{
    void *m_vtbl;            /* +0  */
    void *m_self;            /* +8  self pointer */
    long m_cRef;             /* +16 32-bit refcount */
    unsigned short m_w1;     /* +20 */
    unsigned short m_w2;     /* +22 */
    void *m_vtbl2;           /* +24 */
    void *m_vtbl3;           /* +32 */
    void *m_pad40;           /* +40 */
    wchar_t m_name[8];       /* +44 */
    int m_dir;               /* +60 past the 1995 header */
};

static ULONG STDMETHODCALLTYPE p_AddRef(void *s);

static HRESULT STDMETHODCALLTYPE p_QI(void *s, REFIID r, void **p)
{
    if (!p)
        return E_POINTER;
    *p = NULL;
    if (GuidEq(&r, &IID_IUnknown) || GuidEq(&r, &IID_IUnknownLocal) ||
        IsIUnknownFamily(&r) || IsIPinFamily(&r)) {
        *p = s;
        p_AddRef(s);
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE p_AddRef(void *s)
{
    long *rc = (long *)((char *)s + 16); /* 1995 header refcount */
    if (*rc < 0x7FFFFFFF)
        (*rc)++;
    return (ULONG)*rc;
}
static ULONG STDMETHODCALLTYPE p_Release(void *s)
{
    long *rc = (long *)((char *)s + 16); /* 1995 header refcount */
    /* static object: never freed, floor the count at 1 */
    if (*rc > 1)
        (*rc)--;
    return (ULONG)(*rc - 1);
}
static HRESULT STDMETHODCALLTYPE p_Connect(void *s, void *r, void *m)
{ (void)s; (void)r; (void)m; return E_FAIL; }
static HRESULT STDMETHODCALLTYPE p_ReceiveConnection(void *s, void *c,
                                                     void *m)
{ (void)s; (void)c; (void)m; return E_FAIL; }
static HRESULT STDMETHODCALLTYPE p_Disconnect(void *s)
{ (void)s; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_ConnectedTo(void *s, void **pp)
{ (void)s; if (pp) *pp = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_ConnectionMediaType(void *s, void *m)
{ (void)s; (void)m; return E_FAIL; }
static HRESULT STDMETHODCALLTYPE p_QueryPinInfo(void *s, void *info)
{ (void)s; (void)info; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE p_QueryDirection(void *s, void *pdir)
{
    if (!pdir)
        return E_POINTER;
    *(PIN_DIRECTION *)pdir =
        (PIN_DIRECTION)((struct DummyPin *)s)->m_dir;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_QueryId(void *s, void **id)
{ (void)s; if (id) *id = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_QueryAccept(void *s, void *m)
{ (void)s; (void)m; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_EnumMediaTypes(void *s, void **e)
{ (void)s; (void)e; return VFW_E_NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE p_QueryInternalConnections(void *s, void **ap,
                                                            void *n)
{ (void)s; if (ap) *ap = NULL; if (n) *(ULONG *)n = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_EndOfStream(void *s)
{ (void)s; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_BeginFlush(void *s)
{ (void)s; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_EndFlush(void *s)
{ (void)s; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_NewSegment(void *s, void *a, void *b,
                                               void *c)
{ (void)s; (void)a; (void)b; (void)c; return S_OK; }

/* 1999 IPin vtable: IUnknown(3) + 15 = 18 slots, padded to 32 with
 * harmless E_NOTIMPL stubs (internal 1996 node slots) */
static void *s_dummyPinVtbl[32] = {
    (void *)&p_QI, (void *)&p_AddRef, (void *)&p_Release,
    (void *)&p_Connect, (void *)&p_ReceiveConnection, (void *)&p_Disconnect,
    (void *)&p_ConnectedTo, (void *)&p_ConnectionMediaType,
    (void *)&p_QueryPinInfo, (void *)&p_QueryDirection, (void *)&p_QueryId,
    (void *)&p_QueryAccept, (void *)&p_EnumMediaTypes,
    (void *)&p_QueryInternalConnections, (void *)&p_EndOfStream,
    (void *)&p_BeginFlush, (void *)&p_EndFlush, (void *)&p_NewSegment,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl, (void *)&d_NoImpl, (void *)&d_NoImpl,
    (void *)&d_NoImpl
};
static struct DummyPin s_dummyPinOut = { s_dummyPinVtbl };
static struct DummyPin s_dummyPinIn  = { s_dummyPinVtbl };

/* primes quartz's 1996 riid state at DllMain load (defined in the
 * activation section below, where DGCO_fn/IClassFactoryQ live) */
static void PrimeQuartz(void);

/* the dummy's self pointer / refcount / secondary vtables can only
 * be filled once the address is known: DllMain at process attach */
extern "C" BOOL STDAPICALLTYPE DllMain(HINSTANCE h, DWORD reason,
                                       LPVOID rsv)
{
    (void)h;
    (void)rsv;
    MarkNum("MARK:DllMain reason=", (long)reason);
    if (reason == DLL_PROCESS_ATTACH) {
        Mark("MARK:DllMain -> PrimeQuartz\n");
        PrimeQuartz();
        Mark("MARK:DllMain PrimeQuartz done\n");
        s_dummyFilter.m_self = &s_dummyFilter;
        s_dummyFilter.m_cRef = 1000; /* never reaches 0 in practice */
        s_dummyFilter.m_w1 = 0;
        s_dummyFilter.m_w2 = 0;
        s_dummyFilter.m_vtbl2 = s_dummyVtbl;
        s_dummyFilter.m_vtbl3 = s_dummyVtbl;
        s_dummyFilter.m_pad40 = NULL;
        s_dummyFilter.m_name[0] = 0;
        s_dummyPinOut.m_self = &s_dummyPinOut;
        s_dummyPinOut.m_cRef = 1000; /* never reaches 0 in practice */
        s_dummyPinOut.m_w1 = 0;
        s_dummyPinOut.m_w2 = 0;
        s_dummyPinOut.m_vtbl2 = s_dummyPinVtbl;
        s_dummyPinOut.m_vtbl3 = s_dummyPinVtbl;
        s_dummyPinOut.m_pad40 = NULL;
        s_dummyPinOut.m_name[0] = 0;
        s_dummyPinOut.m_dir = PINDIR_OUTPUT;
        s_dummyPinIn.m_self = &s_dummyPinIn;
        s_dummyPinIn.m_cRef = 1000;
        s_dummyPinIn.m_w1 = 0;
        s_dummyPinIn.m_w2 = 0;
        s_dummyPinIn.m_vtbl2 = s_dummyPinVtbl;
        s_dummyPinIn.m_vtbl3 = s_dummyPinVtbl;
        s_dummyPinIn.m_pad40 = NULL;
        s_dummyPinIn.m_name[0] = 0;
        s_dummyPinIn.m_dir = PINDIR_INPUT;
    }
    return TRUE;
}

/* ----------------------------- the wrapper -------------------------- */

/* Default vtable buffer for new wrappers. The real vtables are defined
 * below the trampolines, so the buffer is filled by memcpy() on the
 * first activation (static storage is ready by then). */
static void *s_defaultFace[256];

/* 1 = inside a top-level DllGetClassObject. A re-entrant call (e.g.
 * a stray nested activation of this proxy's CLSID) must bail out
 * immediately instead of nesting further. Declared here because
 * QI() consults it; defined once, in the activation section. */
static int s_inActivation = 0;

/* defined in the activation section below */
static HRESULT CreateQuartzGraph(IGraphBuilder99 **ppgb);

/* 2002+ IGraphBuilder face vtable (filled at DllGetClassObject
 * entry by init_proxy2002_gb in the vtable section below); the
 * constructor references it for the ERA_2002 default face. */
static void *vtbl_2002_gb[256];

/* 2002+ secondary FACE vtables: the 2002 secondary interfaces
 * (IFindPin, IGraphBuilder2, IMediaFilter) are each carried by their
 * OWN object (CProxyFace) instead of swapping the primary's vtable
 * in place (root cause C). Filled at DllGetClassObject entry by the
 * init_proxy2002_*_face functions in the vtable section below; the
 * face constructor references them. */
static void *vtbl_2002_findpin_face[256];
static void *vtbl_2002_igb2_face[256];
static void *vtbl_2002_mf_face[256];
static void *vtbl_2002_mc_face[256];

/* ------------------------------------------------------------------ */
/* Live-state side table.                                             */
/*                                                                    */
/* The wrapper object itself must contain NO NULL (and no live        */
/* pointers): the 1996 activation layer dereferences a pointer it     */
/* reads at an arbitrary object offset during its post-construction   */
/* phase (verified 2026-11-23 - the read-from-NULL in combase.dll+    */
/* 0x10033e persisted after the 0x28..0xEFF span was sentinel-filled, */
/* proving the read offset is 0xF00+). So the constructor fills the   */
/* ENTIRE object with the self pointer, and the real live state       */
/* (quartz graph pointer, probe flag) lives here, keyed by the        */
/* wrapper's address.                                                 */
/* ------------------------------------------------------------------ */
/* Which face set the wrapper presents. The era lives in the side
 * table (NOT in the object body, which is sentinel-filled and must
 * stay free of live state). */
enum { ERA_1999 = 1, ERA_2002 = 2 };

/* 2002 secondary faces are their OWN objects (CProxyFace), cached
 * per wrapper, indexed by kind. The old design swapped the
 * primary's offset-0 vtable in place on every QI: after
 * QI(IMediaFilter) every OTHER pointer the client holds (VLC:
 * IGraphBuilder + IMediaControl + IVideoWindow in parallel) landed
 * on the MF vtable (root cause C: AddFilter -> MF slot 5 = Run). */
enum { FACE_FINDPIN = 0, FACE_IGB2, FACE_MF, FACE_MC, FACE_KINDS };

class CProxyFace;

/* 2002+ self-contained face: the filters the client added (2002-ABI
 * IBaseFilter objects). The face keeps its OWN list - it does NOT read
 * the 1996 layer's CFilterGraph slots (those stay sentinel-filled; the
 * layer does not book the client's filters there, verified 2026-11-24:
 * after absorbed AddFilters, +0xA8/+0xB0/+0xB8 were still head==tail==
 * self). */
#define FG26_MAX_FILTERS 16
struct Filter26
{
    IBaseFilter2002 *f;
    wchar_t name[32];
};

/* 2002+ self-contained connection ledger: the face performs every
 * ConnectDirect/Disconnect itself, so it answers "is this pin
 * connected?" from its own records. It must NOT ask the pin via
 * ConnectedTo: 2002 IPin slot 4 is ConnectedTo, but on a 1996-ABI
 * pin slot 4 is ReceiveConnection - the two eras' IPin vtables only
 * agree at slots 3 (Connect), 5 (Disconnect), 8 (QueryPinInfo) and
 * 17 (NewSegment). */
#define FG26_MAX_CONNS 16
struct Conn26
{
    IPin *po;
    IPin *pi;
};

struct ProxyState
{
    IUnknown *pUnk;          /* owned ref to the quartz graph */
    IGraphBuilder99 *pGB;    /* aliases the same quartz object */
    int era;                 /* ERA_1999 / ERA_2002 */
    CProxyFace *face[FACE_KINDS]; /* 2002 secondary face objects */
    Filter26 f26[FG26_MAX_FILTERS]; /* 2002+ self-contained filter list */
    int f26n;
    Conn26 f26conn[FG26_MAX_CONNS]; /* 2002+ connection ledger */
    int f26connn;
};
#define FG_PROXY_MAX 16
static struct {
    void *addr;
    ProxyState st;
} g_proxyTab[FG_PROXY_MAX];
static int g_proxyTabN = 0;

/* ---------------- SEH guards for raw client pointers ----------------
 *
 * With ThreadingModel=Both, COM can host the 2002 face (and run its
 * methods) in DllHost.exe while the player hands over RAW pointers
 * (IBaseFilter / IPin / AM_MEDIA_TYPE / wide names / out-params) into
 * its OWN address space - unreadable there, and any dereference is a
 * hard 0xC0000005. Proven 2026-12-10: MPC-BE opened the video source,
 * DllHost died at fgproxy.dll+0x21D7 = f->AddRef() in F26_AddFilter
 * (f=00007FFE320D7D80, an MPC-BE pointer), MPC-BE hung on the RPC and
 * Windows killed it. EVERY era-2 dereference of a client/ledger
 * pointer now goes through FG26_SEH / FG26_GUARD_OUT (or the guarded
 * helpers below): an inaccessible pointer yields a failure HRESULT
 * instead of taking the host process down. This file deliberately
 * avoids <windows.h> (see the header comment), so the SEH filter
 * constant is defined here. */
#ifndef EXCEPTION_EXECUTE_HANDLER
#define EXCEPTION_EXECUTE_HANDLER 1
#endif

/* Guarded evaluation: (result) = (expr), but an access violation
 * while evaluating (expr) yields (onfault) instead of crashing.
 * NOTE: parenthesise (expr) when it contains commas. */
#define FG26_SEH(result, expr, onfault) \
    __try { (result) = (expr); } \
    __except (EXCEPTION_EXECUTE_HANDLER) { (result) = (onfault); }

/* Guarded write of a constant to a client out-parameter: an
 * unreachable out-pointer yields E_POINTER instead of a fault. */
#define FG26_GUARD_OUT(ptr, val) \
    do { \
        if (ptr) { \
            __try { *(ptr) = (val); } \
            __except (EXCEPTION_EXECUTE_HANDLER) { return E_POINTER; } \
        } \
    } while (0)

/* Guarded copy of a client-proposed 2002 media type (raw pointer). */
static int F26_CopyTypeGuarded(const FGMT2002 *src, FGMT2002 *dst)
{
    __try {
        memcpy(dst, src, sizeof(*dst));
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

/* Guarded ledger teardown (wrapper destructor): the filters in f26[]
 * may be raw pointers into another apartment - Release must not
 * fault; a leaked reference is cheaper than a dead host. */
static void F26_ReleaseLedger(ProxyState *st)
{
    for (int i = 0; i < st->f26n; i++)
        if (st->f26[i].f) {
            __try { st->f26[i].f->Release(); }
            __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
}

/* Guarded deep clone of an ENUMERATED (possibly foreign-heap) media
 * type: a partner filter's IEnumMediaTypes may hand out structs whose
 * pbFormat points into another apartment's memory. A fault must not
 * kill the host - it yields "not clonable" instead. dst is zeroed up
 * front, so a failed clone never leaves a foreign pointer behind for
 * the caller's F26_FreeOwnType path to trip over. (A fault DURING the
 * inner memcpy can leak the freshly malloc'd block - acceptable: that
 * path already means "we just survived an AV".) */
static int F26_CloneTypeGuarded(const AM_MEDIA_TYPE *src, AM_MEDIA_TYPE *dst)
{
    memset(dst, 0, sizeof(*dst));
    __try {
        return F26_CloneType(src, dst);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

/* Guarded diagnostic dump of a proposed media type: era GUIDs + the
 * format-block geometry. pmt->pbFormat may be a SHARED client buffer
 * (F26_Type2002to1999 does not copy it - foreign apartment possible),
 * so every read goes through SEH. The geometry is interpreted as
 * FGVih (the legacy layout Yc76Filter fills); a modern-layout client
 * block prints as garbage - which is itself diagnostic, because the
 * 1999 pin would misread it the same way. */
static void LogPropType(const char *tag, const AM_MEDIA_TYPE *mt)
{
    if (!mt) {
        Log("%s: <NULL type>\n", tag);
        return;
    }
    __try {
        if (!mt->pbFormat || mt->cbFormat == 0) {
            Log("%s: maj=%08lX sub=%08lX fmt=%08lX BARE cbFmt=%lu sz=%lu\n",
                tag,
                (unsigned long)mt->majortype.Data1,
                (unsigned long)mt->mediatype.Data1,
                (unsigned long)mt->formattype.Data1,
                (unsigned long)mt->cbFormat,
                (unsigned long)mt->lSampleSize);
            return;
        }
        {
            const FGVih *vih = (const FGVih *)mt->pbFormat;
            Log("%s: maj=%08lX sub=%08lX fmt=%08lX cbFmt=%lu sz=%lu "
                "vih{w=%ld h=%ld bits=%u comp=%08lX img=%lu tpf=%lld}\n",
                tag,
                (unsigned long)mt->majortype.Data1,
                (unsigned long)mt->mediatype.Data1,
                (unsigned long)mt->formattype.Data1,
                (unsigned long)mt->cbFormat,
                (unsigned long)mt->lSampleSize,
                (long)vih->biWidth, (long)vih->biHeight,
                (unsigned)vih->biBitCount,
                (unsigned long)vih->biCompression,
                (unsigned long)vih->biSizeImage,
                (long long)vih->AvgTimePerFrame);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("%s: <type/pbFormat UNREADABLE - foreign apartment?>\n", tag);
    }
}

/* Commit (Run) / decommit (Stop) the allocators of the recorded
 * 2002-face connections.
 *
 * The self-contained 2002 face has no graph manager, and 1999 graphs
 * rely on the graph manager to commit the connection allocators on
 * Run. An uncommitted allocator keeps 0-byte buffers (Commit is what
 * copies the requested properties to the actual ones), so without this
 * the source's buffer-processing loop fails its first
 * GetDeliveryBuffer and 0 samples are delivered (verified 2026-11-24,
 * phase 1).
 *
 * ERA-SAFE VTABLE LAYOUT (root cause of the 2026-11-24 pin death):
 * every real filter object in f26conn[] - both the 1999 YC76 pins and
 * the 2002-era player pins - is a C++ object with the MSVC
 * deleting-destructor vtable prefix:
 *   [scalar dd @0x00, vector dd @0x08, QI @0x10, AddRef @0x18,
 *    Release @0x20, first iface method @0x28, ...]
 * The C-style interface declarations at the top of this file (QI at
 * 0x00) are only valid for THIS proxy's own face objects. The old code
 * compiled p->QueryInterface to `call [rax+0]` - the SCALAR DELETING
 * DESTRUCTOR - which destructed the 1999 YC76 pin in place
 * (~CSourceStream + Teardown + RemovePin, NOT freed, deleting flag =
 * low byte of the riid pointer address = 0) before Run, leaving 0 pins
 * at Run time -> 0 samples (proven 2026-11-24 by the ~CSourceStream
 * backtrace: the kill site was this commit loop in F26_MCRun).
 *
 * The slots used below are era-stable: QI/AddRef/Release at
 * 0x10/0x18/0x20 in both eras; GetAllocator is the 3rd interface
 * method of IMemInputPin AND IMemOutputPin (@0x28) in both eras;
 * Commit/Decommit are the 5th/6th of IMemAllocator (@0x38/@0x40) in
 * both eras.
 *
 * QI riid strategy: the 1999 filters on this machine are compiled
 * against the 10.0 SDK strmiids.lib, whose IID_IMemInputPin /
 * IID_IMemOutputPin members are zero-filled (verified 2026-11-24), so
 * their CBaseInputPin::NonDelegatingQueryInterface matches ONLY a
 * fully zeroed riid - the same zeroed riids the 1996 layer itself
 * sends. 2002-native pins (the player's own render pins) answer the
 * classic values instead. Try the zeroed riid and the classic value on
 * the INPUT pin, plus the classic IID_IMemOutputPin on the OUTPUT pin.
 * Every failure is skipped gracefully: the 1996 layer's own qmgr
 * allocator path works uncommitted (phase 0, verified 2026-11-24). */
struct IUnknownCpp
{
    /* the deleting-destructor prefix: slot-holders only, NEVER called */
    virtual void *fg_dd_scalar(void) = 0;                   /* 0x00 */
    virtual void *fg_dd_vector(void) = 0;                   /* 0x08 */
    virtual HRESULT QueryInterface(const FGGUID &, void **) = 0; /* 0x10 */
    virtual ULONG AddRef(void) = 0;                         /* 0x18 */
    virtual ULONG Release(void) = 0;                        /* 0x20 */
};
struct IMemPinCpp : IUnknownCpp
{
    /* 3rd iface method @0x28 - era-stable: IMemInputPin::GetAllocator
     * (1999 AND 2002) and IMemOutputPin::GetAllocator (2002). */
    virtual HRESULT GetAllocator(IMemAllocator2002 **) = 0;
};
struct IMemAllocatorCpp : IUnknownCpp
{
    virtual HRESULT fg_set_props(void *) = 0;               /* 3 @0x28 */
    virtual HRESULT fg_get_props(void *) = 0;               /* 4 @0x30 */
    virtual HRESULT Commit(void) = 0;                       /* 5 @0x38 */
    virtual HRESULT Decommit(void) = 0;                     /* 6 @0x40 */
};

/* DISABLED 2026-11-24 (teardown-AV fix).
 *
 * The commit/decommit loop is a NO-OP. Proven crash mechanism:
 * f26conn[] holds RAW 1999 pin faces (C++ objects, IPin subobject at
 * base+0x90 for the YC76 CSourceStream). On such an object:
 *   QI@0x10 with a zeroed riid -> Yc76Pin's LENIENT NDQI answers
 *   S_OK + the CUnknown face (base), which is NOT equal to the IPin
 *   face, so the pFace==p guard below used to let it through;
 *   "GetAllocator"@0x28 on the base = NDQI (CUnknown slot 6)
 *   -> lenient again -> "allocator" = the pin base;
 *   "Commit"@0x38 on it  = NonDelegatingRelease (refcount drain,
 *   seen as CUnknown::Release->0 in the [bc] trace);
 *   "Decommit"@0x40 on it = a slot BEYOND the 8-entry CUnknown
 *   vtable -> call through an adjacent .rdata pointer -> 0xC0000005.
 * The CountSink CBaseInputPin is hit the same way (zero-riid QI
 * matches the 10.0-SDK zero-filled IID_IMemInputPin, and 0x28 is
 * beyond its 5-entry IMemInputPin vtable).
 *
 * No commit is needed for the current Phase-1 sink: CTestAllocator
 * allocates a fresh heap buffer per GetBuffer (no pooling), and the
 * 1999 baseclasses never commit allocators at Connect (DecideAllocator
 * leaves both sides uncommitted). Samples flowed fine uncommitted.
 *
 * WHEN RE-ENABLING for real 2002-era player sinks (VLC / MPC-BE), the
 * slot map must be era-exact (the IUnknownCpp/IMemPinCpp/
 * IMemAllocatorCpp structs above are the scaffolding):
 *   1999 CBaseInputPin : GetAllocator @0x80
 *   1999 CBaseOutputPin: GetAllocator @0x88 (IMemOutputPin after
 *                        IPin(11)+IQualityControl(2))
 *   2002 CBaseInputPin : GetAllocator @0x88
 *   IMemAllocator      : Commit/Decommit @0x58/@0x60
 * and the QI must be done with the CLASSIC (non-zero) riids only, so
 * the 1999 zero-filled-IID quirk and the lenient NDQI both answer
 * E_NOINTERFACE on 1999 pins. Verify against a live VLC run before
 * switching this back on. */
static void F26_TouchAllocator(IPin *p, const FGGUID *riid, int commit)
{
    (void)p;
    (void)riid;
    (void)commit;
}

static void F26_CommitAllocators(ProxyState *st, int commit)
{
    if (!st)
        return;
    for (int i = 0; i < st->f26connn; i++) {
        F26_TouchAllocator(st->f26conn[i].pi, &IID_AllZero, commit);
        F26_TouchAllocator(st->f26conn[i].pi,
                           &IID_IMemInputPinClassic, commit);
        F26_TouchAllocator(st->f26conn[i].po,
                           &IID_IMemOutputPinClassic, commit);
    }
}

static ProxyState *PS(void *a)
{
    for (int i = 0; i < g_proxyTabN; i++)
        if (g_proxyTab[i].addr == a)
            return &g_proxyTab[i].st;
    return NULL;
}
static ProxyState *PSAdd(void *a)
{
    if (g_proxyTabN >= FG_PROXY_MAX)
        return NULL;
    g_proxyTab[g_proxyTabN].addr = a;
    g_proxyTab[g_proxyTabN].st.pUnk = NULL;
    g_proxyTab[g_proxyTabN].st.pGB = NULL;
    g_proxyTab[g_proxyTabN].st.era = ERA_1999;
    for (int i = 0; i < FACE_KINDS; i++)
        g_proxyTab[g_proxyTabN].st.face[i] = NULL;
    g_proxyTab[g_proxyTabN].st.f26n = 0;
    g_proxyTab[g_proxyTabN].st.f26connn = 0;
    return &g_proxyTab[g_proxyTabN++].st;
}
static void PSRemove(void *a)
{
    for (int i = 0; i < g_proxyTabN; i++) {
        if (g_proxyTab[i].addr == a) {
            g_proxyTabN--;
            for (int j = i; j < g_proxyTabN; j++)
                g_proxyTab[j] = g_proxyTab[j + 1];
            return;
        }
    }
}

class CProxyGraph
{
public:
    CProxyGraph(int era)
        /* m_vtbl defaults to the 1999 face so the object is always
         * callable, even before the first QI (a NULL vtable slot would
         * crash any stray call, e.g. Release() on the failure path).
         * m_self/m_vtbl2/m_vtbl3 follow the 1995 object header this
         * 1996-era runtime verifies after DllGetClassObject (see the
         * member layout below).
         * The quartz graph is NULL at construction time (lazy init):
         * creating it inside DllGetClassObject would be a NESTED
         * activation, which this runtime cannot handle. It is
         * created at first use, top-level (EnsureQuartz). */
        : m_vtbl(s_defaultFace), m_self(this), m_cRef(1),
          m_w1(0), m_w2(0), m_vtbl2(s_defaultFace),
          m_vtbl3(s_defaultFace), m_pad40(NULL)
    {
        MarkNum("MARK:ctor enter era=", (long)era);
        /* One-time: log the ACTUAL compiled member offsets. The 1995
         * header demands specific offsets, but the in-struct comments
         * are aspirational; the real layout depends on std::atomic<long>
         * sizing + compiler alignment. Ground truth before we fill. */
        {
            static int logged = 0;
            if (!logged) {
                logged = 1;
                Mark("MARK:ctor LAYOUT gate open\n");
                char *b = (char *)this;
                Log("LAYOUT vtbl=%ld self=%ld cRef=%ld w1=%ld w2=%ld "
                    "vt2=%ld vt3=%ld pad40=%ld name=%ld tail=%ld "
                    "sizeof=%ld\n",
                    (long)((char *)&m_vtbl - b),
                    (long)((char *)&m_self - b),
                    (long)((char *)&m_cRef - b),
                    (long)((char *)&m_w1 - b),
                    (long)((char *)&m_w2 - b),
                    (long)((char *)&m_vtbl2 - b),
                    (long)((char *)&m_vtbl3 - b),
                    (long)((char *)&m_pad40 - b),
                    (long)((char *)&m_name - b),
                    (long)((char *)&m_tail - b),
                    (long)sizeof(*this));
            }
        }
        /* Fill the ENTIRE object with the SELF pointer (sentinel).
         * The 1996 activation layer dereferences a pointer it reads
         * at an arbitrary object offset during its post-construction
         * phase; a single NULL anywhere crashes it (read-from-NULL in
         * combase.dll+0x10033e, verified 2026-11-23 - the crash
         * persisted after the 0x28..0xEFF span was sentinel-filled,
         * so the read offset is 0xF00+). Filling every 8-byte slot
         * with `this` guarantees no NULL is ever read back. It also
         * yields correct "empty filter graph" semantics: any head/tail
         * read returns `this` (head==tail==self, the empty sentinel;
         * fgdump, 2026-11-23).
         * m_cRef is atomic - skip it in the raw fill, set it below. */
        {
            char *base = (char *)this;
            for (DWORD_PTR off = 0; off < sizeof(*this); off += 8) {
                if (off == (DWORD_PTR)((char *)&m_cRef - base))
                    continue;
                *(DWORD_PTR *)(base + off) = (DWORD_PTR)this;
            }
        }
        /* Re-establish the header fields that must not be `this`
         * (m_self/m_pad40/m_name correctly remain `this` from the
         * fill - that is the state the 1996 runtime accepted). */
        m_vtbl = s_defaultFace;   /* +0  vtable */
        m_cRef = 1;               /* +16 refcount (atomic store) */
        m_w1 = 0;                 /* +20 */
        m_w2 = 0;                 /* +22 */
        m_vtbl2 = s_defaultFace;  /* +24 secondary vtable */
        m_vtbl3 = s_defaultFace;  /* +32 secondary vtable */
        /* Register the live state in the side table. */
        ProxyState *st = PSAdd(this);
        if (st) {
            st->era = era;
            /* 2002+ wrappers must be callable on the 2002+ face
             * before the first QI (the 1999 default face has a
             * DIFFERENT slot 3 - a 2002+ client's AddFilter would
             * land on the wrong method). */
            if (era == ERA_2002) {
                m_vtbl = vtbl_2002_gb;
                m_vtbl2 = vtbl_2002_gb;
                m_vtbl3 = vtbl_2002_gb;
            }
        }
    }

    /* public: DllGetClassObject may need to `delete` the wrapper on
     * the QI-failure path (no interface reference was handed out) */
    ~CProxyGraph()
    {
        ProxyState *st = PS(this);
        if (st) {
            if (st->pUnk)
                st->pUnk->Release();
            /* st->pGB aliases the same quartz object; not released
             * again */
            /* 2002 self-contained filter list: drop our references
             * (SEH-guarded - the filters may be raw pointers into
             * another apartment; see F26_ReleaseLedger). */
            F26_ReleaseLedger(st);
            PSRemove(this);
        }
    }

    /* IUnknown */
    HRESULT QI(REFIID riid, void **ppv);
    ULONG AddRef(void)
    {
        Mark("MARK:AddRef enter\n");
        /* std::atomic: header-only, no Interlocked* import needed */
        long v = m_cRef.fetch_add(1, std::memory_order_acquire) + 1;
        Log("wrapper: AddRef -> %ld\n", v);
        return (ULONG)v;
    }
    ULONG Release(void)
    {
        Mark("MARK:Release enter\n");
        long prev = m_cRef.fetch_sub(1, std::memory_order_release);
        Log("wrapper: Release %ld -> %ld\n", prev, prev - 1);
        if (prev == 1)
            delete this;
        return (ULONG)(prev - 1);
    }

    /* Lazily create the quartz graph (TOP-LEVEL activation - only
     * valid once the creating CoCreateInstance has returned; see
     * CreateQuartzGraph). Every forwarded method and the QI
     * forwarding path calls this first. */
    HRESULT EnsureQuartz(const char *who)
    {
        Mark("MARK:EQ enter\n");
        ProxyState *st = PS(this);
        if (!st)
            return E_FAIL;
        if (st->pUnk)
            return S_OK;
        Log("EnsureQuartz triggered by: %s\n", who ? who : "?");
        IGraphBuilder99 *pgb = NULL;
        HRESULT hr = CreateQuartzGraph(&pgb);
        if (FAILED(hr))
            return hr;
        /* pgb carries exactly one reference (CreateQuartzGraph
         * released the intermediate IUnknown ref); pUnk takes
         * ownership of it, pGB aliases the same object. */
        st->pUnk = (IUnknown *)pgb;
        st->pGB = pgb;
        Log("quartz graph lazily created: %p\n", (void *)pgb);
        return S_OK;
    }

    /* Fetch the quartz graph from the side table, creating it if
     * needed (top-level). Returns NULL on failure. Every forwarded
     * method uses this. */
    IGraphBuilder99 *GBx(const char *who)
    {
        ProxyState *st = PS(this);
        if (!st)
            return NULL;
        if (FAILED(EnsureQuartz(who)))
            return NULL;
        return st->pGB;
    }

    /* 2002 secondary faces: one object per kind, cached in the side
     * table. A repeat QI for the same kind returns the SAME object
     * with an extra reference; the first QI creates it. */
    CProxyFace *GetOrCreateFace(int kind);

    /* 1999 IFilterGraph - all forwarded to the quartz graph */
    HRESULT F_AddFilter(IBaseFilter *f, const wchar_t *n)
    {
        /* No probe-swallow any more: with the proper IClassFactory,
         * the 1996 COM's CreateInstance no longer lands on this
         * method, so the FIRST AddFilter is always the client's real
         * first filter and must be forwarded. (The old "probe" was
         * the misrouted CreateInstance call; verified gone by the
         * activation log, 2026-11-23.) */
        IGraphBuilder99 *g = GBx("AddFilter");
        if (!g)
            return E_FAIL;
        return g->AddFilter(f, n);
    }
    HRESULT F_RemoveFilter(IBaseFilter *f)
    { IGraphBuilder99 *g = GBx("RemoveFilter"); if (!g) return E_FAIL;
      return g->RemoveFilter(f); }
    HRESULT F_EnumFilters(IEnumFilters **e)
    { IGraphBuilder99 *g = GBx("EnumFilters"); if (!g) return E_FAIL;
      return g->EnumFilters(e); }
    HRESULT F_FindFilterByName(const wchar_t *n, IBaseFilter **f)
    { IGraphBuilder99 *g = GBx("FindFilterByName"); if (!g) return E_FAIL;
      return g->FindFilterByName(n, f); }
    HRESULT F_ConnectDirect(IPin *a, IPin *b, const AM_MEDIA_TYPE *mt)
    { IGraphBuilder99 *g = GBx("ConnectDirect"); if (!g) return E_FAIL;
      return g->ConnectDirect(a, b, mt); }
    HRESULT F_Reconnect(IPin *p)
    { IGraphBuilder99 *g = GBx("Reconnect"); if (!g) return E_FAIL;
      return g->Reconnect(p); }
    HRESULT F_Disconnect(IPin *p)
    { IGraphBuilder99 *g = GBx("Disconnect"); if (!g) return E_FAIL;
      return g->Disconnect(p); }
    HRESULT F_SetDefaultSyncSource(void)
    { IGraphBuilder99 *g = GBx("SetDefaultSyncSource"); if (!g) return E_FAIL;
      return g->SetDefaultSyncSource(); }

    /* 1999 IGraphBuilder - all forwarded */
    HRESULT F_Connect(IPin *a, IPin *b)
    { IGraphBuilder99 *g = GBx("Connect"); if (!g) return E_FAIL;
      return g->Connect(a, b); }
    HRESULT F_Render(IPin *p)
    { IGraphBuilder99 *g = GBx("Render"); if (!g) return E_FAIL;
      return g->Render(p); }
    HRESULT F_RenderFile(const wchar_t *f, const wchar_t *pl)
    { IGraphBuilder99 *g = GBx("RenderFile"); if (!g) return E_FAIL;
      return g->RenderFile(f, pl); }
    HRESULT F_AddSourceFilter(const wchar_t *f, const wchar_t *n, IBaseFilter **pf)
    { IGraphBuilder99 *g = GBx("AddSourceFilter"); if (!g) return E_FAIL;
      return g->AddSourceFilter(f, n, pf); }
    HRESULT F_SetLogFile(DWORD_PTR h)
    { IGraphBuilder99 *g = GBx("SetLogFile"); if (!g) return E_FAIL;
      return g->SetLogFile(h); }
    HRESULT F_Abort(void)
    { IGraphBuilder99 *g = GBx("Abort"); if (!g) return E_FAIL;
      return g->Abort(); }
    HRESULT F_ShouldOperationContinue(void)
    { IGraphBuilder99 *g = GBx("ShouldOperationContinue"); if (!g) return E_FAIL;
      return g->ShouldOperationContinue(); }

    /* ---------------- 2002+ SELF-CONTAINED face (players) -----------
     * The 2002+ face is SELF-CONTAINED: it presents the STANDARD 2002
     * IGraphBuilder layout (AddFilter=3, ConnectDirect=7,
     * FindUnconnected=14, FindPin=15, FindPinByName=16, ...) and does
     * NOT create a real quartz graph. A direct DGCO is impossible for
     * the whole session in a 2002 client process (2002 layer wrappers
     * are always alive; verified 2026-11-24: DGCO 0x80004002 in-place
     * AND on a fresh-thread retry). Instead it keeps its OWN list of
     * the filters the client added (2002-ABI IBaseFilter objects) and
     * translates every 2002+ graph call to 2002-ABI calls on those
     * filter objects. The 1996 layer already wraps the filters and
     * translates their pin/stream calls to 1996, so no real quartz
     * graph is needed: pin Connect and Run/Stop pass straight through
     * the layer. IPin is ABI-identical between 1996 and 2002, so the
     * pins the filters expose are usable directly. */
    HRESULT F26_AddFilter(IBaseFilter2002 *f, const wchar_t *n)
    {
        /* f/n are RAW client pointers: when this call runs in a
         * foreign apartment (DllHost) they are unreadable and the
         * %ls / AddRef dereferences below would be a hard AV - the
         * 2026-12-10 MPC-BE crash site. Everything is SEH-guarded;
         * an unreachable f yields E_FAIL instead of killing the
         * host. */
        __try {
            Log("2002 self-contained: AddFilter f=%p n=%ls\n",
                (void *)f, n ? n : L"(null)");
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("2002 self-contained: AddFilter f=%p n=<unreadable>\n",
                (void *)f);
        }
        /* The 1996 activation layer probes freshly activated graphs
         * with a NULL AddFilter before the client sees the object.
         * Answer S_OK without storing (the 1996 quartz answers that
         * probe S_OK itself). */
        if (!f && !n)
            return S_OK;
        if (!f)
            return E_INVALIDARG;
        ProxyState *st = PS(this);
        if (!st)
            return E_FAIL;
        if (st->f26n >= FG26_MAX_FILTERS)
            return E_FAIL;
        ULONG ar = 0;
        FG26_SEH(ar, (f->AddRef()), 0);
        if (ar == 0) {
            Log("2002 self-contained: AddFilter f=%p UNREADABLE - E_FAIL\n",
                (void *)f);
            return E_FAIL;
        }
        st->f26[st->f26n].f = f;
        if (n) {
            int i;
            __try {
                for (i = 0; n[i] && i < 31; i++)
                    st->f26[st->f26n].name[i] = n[i];
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                i = 0;
            }
            st->f26[st->f26n].name[i] = 0;
        } else {
            st->f26[st->f26n].name[0] = 0;
        }
        st->f26n++;
        return S_OK;
    }
    HRESULT F26_RemoveFilter(IBaseFilter2002 *f)
    {
        ProxyState *st = PS(this);
        if (!st || !f)
            return E_FAIL;
        for (int i = 0; i < st->f26n; i++) {
            if (st->f26[i].f == f) {
                /* SEH-guarded: f may be a raw pointer into another
                 * apartment (unreadable Release target). */
                ULONG rel = 0;
                FG26_SEH(rel, (f->Release()), 0);
                for (int j = i; j < st->f26n - 1; j++)
                    st->f26[j] = st->f26[j + 1];
                st->f26n--;
                return S_OK;
            }
        }
        return E_FAIL;
    }
    HRESULT F26_EnumFilters(IEnumFilters **e)
    {
        /* Not needed by the basic player flow (AddFilter / FindPin /
         * ConnectDirect / Run). A real IEnumUnknown over the list can
         * be added if a player demands it. */
        (void)e;
        return E_NOTIMPL;
    }
    HRESULT F26_FindFilterByName(const wchar_t *n, IBaseFilter2002 **f)
    {
        ProxyState *st = PS(this);
        if (!st || !n || !f)
            return E_POINTER;
        /* n (client name) and f (client out-param) are raw pointers -
         * SEH-guard every dereference (foreign-apartment hosting). */
        __try { *f = NULL; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return E_POINTER; }
        for (int i = 0; i < st->f26n; i++) {
            int match = 0;
            FG26_SEH(match, (wcscmp(st->f26[i].name, n) == 0), 0);
            if (!match)
                continue;
            *f = st->f26[i].f;   /* f proven writable above */
            ULONG ar = 0;
            FG26_SEH(ar, ((*f)->AddRef()), 0);
            if (ar == 0) {
                *f = NULL;
                return E_FAIL;
            }
            return S_OK;
        }
        return VFW_E_NOT_FOUND;
    }
    HRESULT F26_ConnectDirect(IPin *a, IPin *b, const AM_MEDIA_TYPE *mt)
    {
        /* a/b are 2002-ABI pins (slot 3 Connect is identical in both
         * eras). Drive the connection from the SOURCE (output) pin:
         * its Connect negotiates the media type and calls the dest
         * pin's slot 4 (ReceiveConnection 1996 / ConnectedTo 2002 -
         * the layer's own wrappers are self-consistent). The 1996
         * layer translates the 2002 pin Connect to the 1996 pin
         * Connect on the real filter.
         *
         * PRE-NEGOTIATION: with a NULL mt the 1999 pin runs its 2-pass
         * media-type enumeration (pass 0: the receiver's
         * EnumMediaTypes, pass 1: its own). On a 2002-ABI partner
         * that pass is era-unsafe (2002 IPin slot 12 is
         * GetDeliveryBuffer, not EnumMediaTypes), and across eras the
         * media-type GUID values differ (this 1999 filter emits the
         * 10.0-SDK 'vids' variant while 1996 renderers compare the
         * classic values). A FULLY-SPECIFIED pmt (pbFormat != NULL)
         * short-circuits the enumeration entirely: 1999
         * CBasePin::Connect goes straight to AttemptConnection. */
        if (!a || !b)
            return E_POINTER;
        ProxyState *st = PS(this);
        AM_MEDIA_TYPE built;
        AM_MEDIA_TYPE client1999;
        int haveBuilt = 0;
        int usedFallback = 0;   /* pmt built by F26_BuildFallbackYuy2 */
        int enumWasFull = 0;    /* pre-negotiated enum type had a block */
        const AM_MEDIA_TYPE *pmt = NULL;

        if (mt) {
            /* Client-proposed type: a 2002+ client writes it in the
             * 2002 layout (FGMT2002). The 2002 wrapper pins pass the
             * pointer straight through to the 1999 pins, so translate
             * it to the 1999 layout first. mt is a RAW client
             * pointer - SEH-guard the copy (foreign apartment). */
            FGMT2002 c2002;
            if (!F26_CopyTypeGuarded((const FGMT2002 *)mt, &c2002)) {
                Log("2002 self-contained: ConnectDirect mt=%p "
                    "UNREADABLE - E_POINTER\n", (const void *)mt);
                return E_POINTER;
            }
            F26_Type2002to1999(&c2002, &client1999);
            pmt = &client1999;
        }
        if (!pmt && st) {
            int i;
            /* 1) The partner filter that owns pin 'a' (Fix 1a - source
             *    enumeration, self-updating): walk the ledger; for each
             *    filter enumerate ALL of its pins (GetPin 0.. until it
             *    fails - 'a' need NOT be pin 0; the old GetPin(0)-only
             *    compare missed every filter whose matching pin sat at
             *    index > 0) and enumerate the owner's media types
             *    (capped at 8) instead of only the first. The pbFormat
             *    requirement is DROPPED: the 1999 CEnumMediaTypes hands
             *    out FORMAT-LESS types (pbFormat NULL - amfilter.cpp
             *    L1399), so the old code skipped every one of them and
             *    fell through to the stale static fallback. Enumeration
             *    runs at connect time, so it tracks the source's
             *    CURRENT mode - a 320x240 proposal can no longer go
             *    stale against a 160x136 pin. Preference: a FULLY
             *    specified type first (2002-era receivers require the
             *    format block, and a dimension-correct full type also
             *    passes the source's CheckMediaType), else the first
             *    BARE type (what the ladder's bare rung would have
             *    proposed anyway - proposing it first saves a round). */
            AM_MEDIA_TYPE *enumBare = NULL; /* borrowed CoTaskMem ptr */
            for (i = 0; i < st->f26n && !haveBuilt; i++) {
                int pinIdx;
                int ownerPin = -1;
                /* Ledger filter pointers are raw client objects -
                 * SEH-guard the 2002-ABI calls AND the pin Release
                 * (foreign apartment). */
                for (pinIdx = 0; pinIdx < 16; pinIdx++) {
                    IPin *p = NULL;
                    HRESULT hgp = E_FAIL;
                    FG26_SEH(hgp, (st->f26[i].f->GetPin(pinIdx, &p)), E_FAIL);
                    if (hgp != S_OK || !p)
                        break;      /* no (more) pins on this filter */
                    if (p == a)
                        ownerPin = pinIdx;
                    {
                        HRESULT hgr = E_FAIL;
                        FG26_SEH(hgr, (p->Release()), E_FAIL);
                        (void)hgr;
                    }
                    if (ownerPin >= 0)
                        break;      /* found it - ref already dropped */
                }
                if (ownerPin < 0)
                    continue;
                Log("2002 self-contained: pre-negotiation: pin a=%p is "
                    "pin %d of ledger filter %d '%ls'\n",
                    (void *)a, ownerPin, i, st->f26[i].name);
                {
                    IEnumMediaTypes2002 *pEnum = NULL;
                    HRESULT hgm = E_FAIL;
                    FG26_SEH(hgm,
                        (st->f26[i].f->GetMediaTypes(&pEnum)), E_FAIL);
                    if (SUCCEEDED(hgm) && pEnum) {
                        /* Next hands back CoTaskMemAlloc'd type POINTERS
                         * (array-of-pointers ABI, see IEnumMediaTypes2002).
                         * Walk up to 8 types; a FULL one is cloned into
                         * our own storage and wins immediately; the first
                         * BARE one is kept as the fallback choice. */
                        ULONG k;
                        for (k = 0; k < 8 && !haveBuilt; k++) {
                            AM_MEDIA_TYPE *t = NULL;
                            ULONG got = 0;
                            HRESULT hgn = E_FAIL;
                            FG26_SEH(hgn, (pEnum->Next(1, &t, &got)), E_FAIL);
                            if (hgn != S_OK || !t)
                                break;  /* S_FALSE = end; fault = stop */
                            if (t->pbFormat && t->cbFormat > 0) {
                                if (F26_CloneTypeGuarded(t, &built)) {
                                    haveBuilt = 1;
                                    enumWasFull = 1;
                                }
                                F26_FreeEnumType(t);
                                break;  /* full type wins - stop here */
                            }
                            if (!enumBare)
                                enumBare = t;   /* keep; freed below */
                            else
                                F26_FreeEnumType(t);
                        }
                        {
                            HRESULT hgr = E_FAIL;
                            FG26_SEH(hgr, (pEnum->Release()), E_FAIL);
                            (void)hgr;
                        }
                        if (!haveBuilt && enumBare) {
                            if (F26_CloneTypeGuarded(enumBare, &built))
                                haveBuilt = 1;  /* enumWasFull stays 0 */
                            F26_FreeEnumType(enumBare);
                            enumBare = NULL;
                        }
                    } else {
                        Log("2002 self-contained: pre-negotiation: "
                            "GetMediaTypes on filter %d -> 0x%08X\n",
                            i, (unsigned)hgm);
                    }
                }
            }
            /* 2) fallback: the YC76 pin-default 160x136 YUY2 type. */
            if (!haveBuilt && F26_BuildFallbackYuy2(&built)) {
                haveBuilt = 1;
                usedFallback = 1;
            }
            if (haveBuilt)
                pmt = &built;
        }
        /* Suffix fix (was "(pre-negotiated)" for ANY built type, which
         * lied for client proposals and hid the fallback): name the
         * actual source of pmt. */
        Log("2002 self-contained: ConnectDirect a=%p b=%p mt=%p %s\n",
            (void *)a, (void *)b, (const void *)pmt,
            mt ? "[client]"
               : (usedFallback ? "[pre-negotiated:fallback]"
               : (haveBuilt ? (enumWasFull ? "[pre-negotiated:enum-full]"
                                           : "[pre-negotiated:enum-bare]")
                            : "[none]")));
        LogPropType("rung1", pmt);
        /* a/b are RAW client pins - SEH-guard the Connect (and the
         * whole re-proposal ladder below): unreadable pins yield a
         * failure HRESULT instead of a host-killing AV. */
        HRESULT hr = E_FAIL;
        FG26_SEH(hr, (a->Connect(b, pmt)), E_POINTER);
        /* Cross-era type-negotiation ladder.
         *
         * A receiver's CheckMediaType (both eras) exact-matches the
         * proposed type against the types IT enumerates, and the 1999
         * CEnumMediaTypes hands those out FORMAT-LESS (pbFormat=NULL,
         * cbFormat=0 - amfilter.cpp L1399). Empirically (2026-11-24):
         * the 1996 NullRenderer accepted the bare WM type on the old
         * NULL-mt path but rejects the same type once it carries a
         * 64-byte format block (0x8004022A = 1999
         * VFW_E_TYPE_NOT_ACCEPTED); the 1996 VideoRenderer rejects
         * the WM-variant GUIDs outright (0x80040207); a 2002-era
         * receiver (VLC's in-process memory output) wants the full
         * WM-variant type. So walk the 2x2 space in likelihood
         * order, each rung only on a type-rejection HRESULT:
         *   rung 1: WM GUIDs + format block   (2002-era receivers)
         *   rung 2: WM GUIDs, bare            (1996-era lenient)
         *   rung 3: classic GUIDs + format    (1996-era renderers)
         *   rung 4: classic GUIDs, bare       (1996-era, last resort)
         * Each failed attempt is unwound by the 1999 pin's own
         * BreakConnect (amfilter.cpp L1774), so re-proposing is safe.
         * The source pin (YC76) accepts both GUID families and bare
         * types (Yc76Pin::CheckMediaType/SetMediaType). */
        if (F26_IsTypeReject(hr)) {
            AM_MEDIA_TYPE v;
            /* Guarded clone: pmt may be the TRANSLATED CLIENT type whose
             * pbFormat is a shared foreign buffer (F26_Type2002to1999
             * does not copy it) - an unguarded memcpy could fault. */
            if (F26_CloneTypeGuarded(pmt, &v)) {
                /* rung 2 (Fix 1b - bare FIRST among the retries): same
                 * era GUIDs, format block stripped. Empirically the bare
                 * WM type survives the most endpoints: the YC76 source
                 * accepts it (CheckMediaType keeps the current mode) and
                 * the 1996-era lenient receivers reject ANY format block,
                 * so bare is re-proposed before the classic variants. */
                if (pmt->cbFormat > 0) {
                    AM_MEDIA_TYPE bare = v;
                    bare.pbFormat = NULL;
                    bare.cbFormat = 0;
                    Log("2002 self-contained: ConnectDirect 0x%08X, "
                        "re-proposing bare (no format block)\n",
                        (unsigned)hr);
                    LogPropType("rung2-bare", &bare);
                    FG26_SEH(hr, (a->Connect(b, &bare)), E_POINTER);
                }
                /* rung 3: classic GUIDs, format block kept */
                if (F26_IsTypeReject(hr) && F26_RewriteToClassic(&v)) {
                    Log("2002 self-contained: ConnectDirect 0x%08X, "
                        "re-proposing classic-variant GUIDs\n",
                        (unsigned)hr);
                    LogPropType("rung3-classic", &v);
                    FG26_SEH(hr, (a->Connect(b, &v)), E_POINTER);
                    /* rung 4: classic GUIDs, bare */
                    if (F26_IsTypeReject(hr) && v.cbFormat > 0) {
                        v.pbFormat = NULL;
                        v.cbFormat = 0;
                        Log("2002 self-contained: ConnectDirect 0x%08X, "
                            "re-proposing classic bare\n",
                            (unsigned)hr);
                        LogPropType("rung4-classic-bare", &v);
                        FG26_SEH(hr, (a->Connect(b, &v)), E_POINTER);
                    }
                }
                F26_FreeOwnType(&v);
            }
        }
        if (haveBuilt)
            F26_FreeOwnType(&built);
        if (SUCCEEDED(hr)) {
            /* Ledger: FindUnconnected consults this instead of
             * calling ConnectedTo on the pin (not era-safe). */
            ProxyState *st = PS(this);
            if (st) {
                int i;
                for (i = 0; i < st->f26connn; i++)
                    if (st->f26conn[i].po == a)
                        break;
                if (i < st->f26connn) {
                    st->f26conn[i].pi = b;
                } else if (st->f26connn < FG26_MAX_CONNS) {
                    st->f26conn[st->f26connn].po = a;
                    st->f26conn[st->f26connn].pi = b;
                    st->f26connn++;
                }
            }
        }
        Log("2002 self-contained: ConnectDirect a=%p b=%p -> 0x%08X\n",
            (void *)a, (void *)b, (unsigned)hr);
        return hr;
    }
    HRESULT F26_Reconnect(IPin *p)
    {
        /* Best effort: a full reconnect needs the connected partner;
         * the basic player flow does not use it. */
        (void)p;
        return S_OK;
    }
    HRESULT F26_Disconnect(IPin *p)
    {
        if (!p)
            return E_POINTER;
        ProxyState *st = PS(this);
        if (st) {
            /* drop ledger entries referencing this pin */
            for (int i = 0; i < st->f26connn; i++) {
                if (st->f26conn[i].po == p || st->f26conn[i].pi == p) {
                    st->f26connn--;
                    for (int j = i; j < st->f26connn; j++)
                        st->f26conn[j] = st->f26conn[j + 1];
                    i--;
                }
            }
        }
        /* p is a RAW client pin - SEH-guard the Disconnect. */
        HRESULT hr = E_FAIL;
        FG26_SEH(hr, (p->Disconnect()), E_FAIL);
        return hr;
    }

    /* 2002+ IMediaFilter face (IUnknown-based: Stop=3 Pause=4 Run=5
     * GetPrerollTimes=6 GetState=7). Self-contained: drive the
     * client's filter objects directly (2002-ABI IMediaFilter on each
     * filter in the list). No quartz graph. */
    HRESULT F26_MFStop(void)
    {
        ProxyState *st = PS(this);
        if (!st)
            return S_OK;
        HRESULT hr = S_OK;
        for (int i = 0; i < st->f26n; i++) {
            /* Ledger filters are raw client objects - guard. */
            HRESULT h = E_FAIL;
            FG26_SEH(h, (st->f26[i].f->Stop()), E_FAIL);
            if (FAILED(h) && SUCCEEDED(hr))
                hr = h;
        }
        F26_CommitAllocators(st, 0);
        Log("2002 self-contained: Stop (n=%d) hr=0x%08X\n",
            st->f26n, (unsigned)hr);
        return hr;
    }
    HRESULT F26_MFPause(void)
    {
        ProxyState *st = PS(this);
        if (!st)
            return S_OK;
        F26_CommitAllocators(st, 1);
        HRESULT hr = S_OK;
        for (int i = 0; i < st->f26n; i++) {
            HRESULT h = E_FAIL;
            FG26_SEH(h, (st->f26[i].f->Pause()), E_FAIL);
            if (FAILED(h) && SUCCEEDED(hr))
                hr = h;
        }
        return hr;
    }
    HRESULT F26_MFRun(REFERENCE_TIME t)
    {
        ProxyState *st = PS(this);
        if (!st)
            return S_OK;
        F26_CommitAllocators(st, 1);
        HRESULT hr = S_OK;
        for (int i = 0; i < st->f26n; i++) {
            HRESULT h = E_FAIL;
            FG26_SEH(h, (st->f26[i].f->Run(t)), E_FAIL);
            if (FAILED(h) && SUCCEEDED(hr))
                hr = h;
        }
        Log("2002 self-contained: Run (n=%d) hr=0x%08X\n",
            st->f26n, (unsigned)hr);
        return hr;
    }
    HRESULT F26_MFGetPreroll(ULONG *pPreroll, ULONG *pStartup)
    {
        /* Client out-params - SEH-guard the writes. */
        FG26_GUARD_OUT(pPreroll, (ULONG)0);
        FG26_GUARD_OUT(pStartup, (ULONG)0);
        return S_OK;
    }
    HRESULT F26_MFGetState(DWORD ms, int *st)
    {
        ProxyState *s = PS(this);
        if (!s) {
            if (st)
                FG26_GUARD_OUT(st, 0);
            return S_OK;
        }
        if (s->f26n == 0) {
            if (st)
                FG26_GUARD_OUT(st, 0); /* stopped */
            return S_OK;
        }
        /* Report the first filter's state (all filters share the graph
         * run state in the basic flow). f26[0].f is a raw client
         * pointer and st is a client out-param - SEH-guard both
         * (foreign-apartment hosting). */
        int state = 0;
        HRESULT h = E_FAIL;
        FG26_SEH(h, (s->f26[0].f->GetState(ms, &state)), E_FAIL);
        if (FAILED(h))
            return h;
        if (st)
            FG26_GUARD_OUT(st, state);
        return S_OK;
    }

    /* 2002+ IMediaControl face (IUnknown-based: Stop=3, Pause=4,
     * Run=5, GetPosition=6, SetPosition=7, GetDuration=8, GetRate=9,
     * SetRate=10, GetPositions=11, GetCurrentPosition=12,
     * GetAvailable=13, GetLength=14, GetRateRanges=15). Self-contained:
     * transport drives the client's filter objects (2002-ABI
     * IMediaFilter on each); position/length/rate are synthesized -
     * a capture stream has no seekable timeline. */
    HRESULT F26_MCStop(void)
    {
        ProxyState *st = PS(this);
        if (!st)
            return S_OK;
        HRESULT hr = S_OK;
        for (int i = 0; i < st->f26n; i++) {
            /* Ledger filters are raw client objects - guard. */
            HRESULT h = E_FAIL;
            FG26_SEH(h, (st->f26[i].f->Stop()), E_FAIL);
            if (FAILED(h) && SUCCEEDED(hr))
                hr = h;
        }
        F26_CommitAllocators(st, 0);
        return hr;
    }
    HRESULT F26_MCPause(void)
    {
        ProxyState *st = PS(this);
        if (!st)
            return S_OK;
        F26_CommitAllocators(st, 1);
        HRESULT hr = S_OK;
        for (int i = 0; i < st->f26n; i++) {
            /* Ledger filters are raw client objects - guard. */
            HRESULT h = E_FAIL;
            FG26_SEH(h, (st->f26[i].f->Pause()), E_FAIL);
            if (FAILED(h) && SUCCEEDED(hr))
                hr = h;
        }
        return hr;
    }
    HRESULT F26_MCRun(REFERENCE_TIME t)
    {
        ProxyState *st = PS(this);
        if (!st)
            return S_OK;
        F26_CommitAllocators(st, 1);
        HRESULT hr = S_OK;
        for (int i = 0; i < st->f26n; i++) {
            /* Ledger filters are raw client objects - guard. */
            HRESULT h = E_FAIL;
            FG26_SEH(h, (st->f26[i].f->Run(t)), E_FAIL);
            if (FAILED(h) && SUCCEEDED(hr))
                hr = h;
        }
        Log("2002 self-contained: MC Run (n=%d) hr=0x%08X\n",
            st->f26n, (unsigned)hr);
        return hr;
    }
    /* Synthesized transport getters: the out-params are RAW client
     * pointers - SEH-guard every write (foreign apartment). */
    HRESULT F26_MCGetPosition(long long *p)
    { FG26_GUARD_OUT(p, (long long)0); return S_OK; }
    HRESULT F26_MCSetPosition(long long)
    { return S_OK; } /* capture: no seek */
    HRESULT F26_MCGetDuration(long long *p)
    { FG26_GUARD_OUT(p, (long long)0); return S_OK; }
    HRESULT F26_MCGetRate(float *r)
    { FG26_GUARD_OUT(r, 1.0f); return S_OK; }
    HRESULT F26_MCSetRate(float)
    { return S_OK; }
    HRESULT F26_MCGetPositions(long long *a, long long *b)
    { FG26_GUARD_OUT(a, (long long)0); FG26_GUARD_OUT(b, (long long)0);
      return S_OK; }
    HRESULT F26_MCCurrentPosition(long long *p)
    { FG26_GUARD_OUT(p, (long long)0); return S_OK; }
    HRESULT F26_MCGetAvailable(long long *a, long long *b)
    { FG26_GUARD_OUT(a, (long long)0); FG26_GUARD_OUT(b, (long long)0);
      return S_OK; }
    HRESULT F26_MCGetLength(long long *p)
    { FG26_GUARD_OUT(p, (long long)0); return S_OK; }
    HRESULT F26_MCGetRateRanges(float *a, float *b)
    { FG26_GUARD_OUT(a, 1.0f); FG26_GUARD_OUT(b, 1.0f); return S_OK; }

    /* 2002+ IGraphBuilder::FindPin (slot 15) / IFindPin::FindPin:
     * (CAUUID *pUnconnected, CAUUID *pPin, IPin *pUnconnectedPin,
     *  PIN_DIRECTION, IPin **). The media-type CAUUIDs are not
     * matched (this camera exposes one format per pin); the direction
     * is derived from pUnconnectedPin when given, else from the
     * explicit direction parameter. */
    HRESULT FindPin2002(IPin *pUnconnPin, PIN_DIRECTION dir, IPin **ppPin)
    {
        if (pUnconnPin) {
            /* pUnconnPin is a RAW client pin - SEH-guard QueryDirection
             * (foreign-apartment hosting). */
            PIN_DIRECTION d = PINDIR_INPUT;
            HRESULT hqd = E_FAIL;
            FG26_SEH(hqd, (pUnconnPin->QueryDirection(&d)), E_FAIL);
            if (S_OK == hqd)
                dir = (d == PINDIR_INPUT) ? PINDIR_OUTPUT : PINDIR_INPUT;
        }
        Log("2002 face: FindPin (synth, dir=%d)\n", (int)dir);
        return FindUnconnected(dir, ppPin);
    }

    /* 2000+ methods the 1996 quartz does not have */
    HRESULT FindPinByName(const wchar_t *name, PIN_DIRECTION dir, IPin **ppPin);
    HRESULT FindUnconnected(PIN_DIRECTION dir, IPin **ppPin);

private:
    /* The object header MUST match the 1995 COM layout that this
     * system's 1996-era runtime verifies after DllGetClassObject
     * (verified 2026-11-23 by hexdumping a live quartz graph object):
     *   +0  vtable pointer
     *   +8  self pointer (must point back at the object)
     *   +16 32-bit reference count
     *   +20 two WORDs, +24/+32 secondary vtable pointers,
     *   +40 zero, +44 short wide name.
     * The old layout had the 64-bit atomic refcount at +8; the runtime
     * read it as the self pointer (value 1) and rejected the object
     * (outer CoCreateInstance -> E_INVALIDARG / E_NOINTERFACE). */
    void *m_vtbl;                /* +0  face vtable, swapped by QI() */
    void *m_self;                /* +8  1995 header: self pointer */
    std::atomic<long> m_cRef;    /* +16 1995 header: 32-bit refcount */
    unsigned short m_w1;         /* +20 (unused) */
    unsigned short m_w2;         /* +22 (unused) */
    void *m_vtbl2;               /* +24 (points at a valid face vtable) */
    void *m_vtbl3;               /* +32 (points at a valid face vtable) */
    void *m_pad40;               /* +40 (unused) */
    wchar_t m_name[8];           /* +44 (unused) */
    /* +0x40 .. +0xF18: the rest of the object. Filled ENTIRELY with
     * the self pointer in the constructor (no NULLs, no live
     * pointers anywhere - the 1996 activation layer dereferences a
     * pointer read at an arbitrary offset, verified 2026-11-23).
     * The live state (quartz pointer, probe flag) lives in the side
     * table g_proxyTab, keyed by the object's address. */
    unsigned char m_tail[0xED8];  /* +0x40 .. +0xF18 (sentinel-filled) */
};

/* ------------------------- 2002 face objects ------------------------ */
/* Each 2002 secondary interface (IFindPin, IGraphBuilder2,
 * IMediaFilter) is a SEPARATE heap object carrying the full 1995
 * object header - vtbl@0, self@8, 32-bit cRef@16, w1@20, w2@22,
 * secondary vtables, pad, wide name (same shape as DummyFilter and
 * the wrapper above; the 1996 runtime reads and manipulates that
 * header on every object it touches). The owner (CProxyGraph *)
 * pointer sits at the END of the object. The PRIMARY object keeps
 * its 2002-GB vtable at offset 0 and is never re-pointed.
 *
 * Refcounting: the face cRef (header@16, 32-bit) counts FACE
 * references only - layer-compatible, exactly like the dummy's.
 * The face also holds one reference on its owner, so a face can
 * never outlive the wrapper. QI semantics (slot 0): QI for the
 * face's own kind -> the same face object + AddRef; IUnknown family
 * (incl. the 1996 layer's zeroed/stale riid) -> the face itself;
 * everything else -> the owner's QI (IFilterGraph/IGraphBuilder
 * answer with the PRIMARY object on the 2002-GB vtable). */
class CProxyFace
{
public:
    CProxyFace(CProxyGraph *owner, int kind)
        : m_vtbl(NULL), m_self(this), m_cRef(1),
          m_w1(0), m_w2(0), m_vtbl2(NULL), m_vtbl3(NULL),
          m_pad40(NULL), m_owner(owner),
          m_kind(kind)
    {
        /* Sentinel-fill the whole object (no NULLs) - the same
         * invariant as the wrapper; the header fields and the tail
         * are re-set below (the fill clobbers them). */
        char *base = (char *)this;
        for (DWORD_PTR off = 0; off < sizeof(*this); off += 8) {
            if (off == (DWORD_PTR)((char *)&m_cRef - base))
                continue;
            *(DWORD_PTR *)(base + off) = (DWORD_PTR)this;
        }
        switch (kind) {
        case FACE_FINDPIN:
            m_vtbl = vtbl_2002_findpin_face;
            m_vtbl2 = vtbl_2002_findpin_face;
            m_vtbl3 = vtbl_2002_findpin_face;
            break;
        case FACE_IGB2:
            m_vtbl = vtbl_2002_igb2_face;
            m_vtbl2 = vtbl_2002_igb2_face;
            m_vtbl3 = vtbl_2002_igb2_face;
            break;
        case FACE_MF:
            m_vtbl = vtbl_2002_mf_face;
            m_vtbl2 = vtbl_2002_mf_face;
            m_vtbl3 = vtbl_2002_mf_face;
            break;
        case FACE_MC:
            m_vtbl = vtbl_2002_mc_face;
            m_vtbl2 = vtbl_2002_mc_face;
            m_vtbl3 = vtbl_2002_mc_face;
            break;
        default:
            break;
        }
        m_cRef = 1;
        m_w1 = 0;
        m_w2 = 0;
        m_pad40 = NULL;
        m_name[0] = 0;
        m_owner = owner;
        m_kind = kind;
        owner->AddRef(); /* the face keeps the wrapper alive */
        Log("face created kind=%d at %p (owner %p)\n",
            kind, (void *)this, (void *)owner);
    }

    ~CProxyFace()
    {
        CProxyGraph *o = m_owner;
        ProxyState *st = PS(o);
        if (st && st->face[m_kind] == this)
            st->face[m_kind] = NULL;
        Log("face kind=%d deleted (owner %p)\n", m_kind, (void *)o);
        o->Release();
    }

    CProxyGraph *Ow(void) const { return m_owner; }

    /* slot 0: see the class comment. The lenient IUnknown-family
     * answer also absorbs the 1996 layer's verification QI. */
    HRESULT QI(REFIID riid, void **ppv)
    {
        if (!ppv)
            return E_POINTER;
        *ppv = NULL;
        switch (m_kind) {
        case FACE_FINDPIN:
            if (GuidEqLoose(&riid, &IID_IFindPin)) {
                *ppv = (void *)this;
                AddRef();
                return S_OK;
            }
            break;
        case FACE_IGB2:
            if (GuidEqLoose(&riid, &IID_IGraphBuilder2)) {
                *ppv = (void *)this;
                AddRef();
                return S_OK;
            }
            break;
        case FACE_MF:
            if (GuidEqLoose(&riid, &IID_IMediaFilter)) {
                *ppv = (void *)this;
                AddRef();
                return S_OK;
            }
            break;
        case FACE_MC:
            if (GuidEqLoose(&riid, &IID_IMediaControl)) {
                *ppv = (void *)this;
                AddRef();
                return S_OK;
            }
            break;
        default:
            break;
        }
        if (GuidEq(&riid, &IID_AllZero) ||
            GuidEq(&riid, &IID_IUnknown) ||
            GuidEq(&riid, &IID_IUnknownLocal) ||
            IsIUnknownFamily(&riid)) {
            *ppv = (void *)this;
            AddRef();
            return S_OK;
        }
        Log("face kind=%d QI -> owner\n", m_kind);
        return m_owner->QI(riid, ppv);
    }

    /* Face cRef only (header@16) - the 1996 layer's expectation */
    ULONG AddRef(void)
    {
        long v = m_cRef.fetch_add(1, std::memory_order_acquire) + 1;
        return (ULONG)v;
    }
    ULONG Release(void)
    {
        long prev = m_cRef.fetch_sub(1, std::memory_order_release);
        if (prev == 1)
            delete this;
        return (ULONG)(prev - 1);
    }

private:
    void *m_vtbl;              /* +0  face vtable */
    void *m_self;              /* +8  self pointer */
    std::atomic<long> m_cRef;  /* +16 32-bit refcount */
    unsigned short m_w1;       /* +20 */
    unsigned short m_w2;       /* +22 */
    void *m_vtbl2;             /* secondary vtable */
    void *m_vtbl3;             /* secondary vtable */
    void *m_pad40;             /* pad */
    wchar_t m_name[8];         /* short wide name */
    CProxyGraph *m_owner;      /* END of object */
    int m_kind;                /* FACE_FINDPIN / FACE_IGB2 / FACE_MF */
};

CProxyFace *CProxyGraph::GetOrCreateFace(int kind)
{
    ProxyState *st = PS(this);
    if (!st)
        return NULL;
    if (st->face[kind]) {
        st->face[kind]->AddRef();
        return st->face[kind];
    }
    CProxyFace *f = new CProxyFace(this, kind);
    st->face[kind] = f; /* the returned reference belongs to the
                           * caller (the QI'ing client) */
    return f;
}

/* ------------------------- class factory ---------------------------- */
/* The 1996 COM activation protocol (standard inproc):
 *   1. DllGetClassObject(rcls, IID_IClassFactory, &pFactory)
 *   2. pFactory->CreateInstance(pvOuter, riid, &pObj)  [slot 3]
 *   3. pObj is returned to the client.
 * The factory is a SEPARATE object from the graph wrapper. Its
 * CreateInstance creates the wrapper and QIs it for the requested
 * riid, setting *ppv (which the object-direct design never did ->
 * the read-from-NULL crash). The factory object is also
 * sentinel-filled (no NULLs) like the wrapper, in case the 1996
 * layer does post-construction reads on it. */
static void *s_factoryFace[256];

class CProxyFactory
{
public:
    CProxyFactory(int era)
        : m_vtbl(s_factoryFace), m_self(this), m_cRef(1),
          m_w1(0), m_w2(0), m_vtbl2(s_factoryFace),
          m_vtbl3(s_factoryFace), m_pad40(NULL), m_era(era)
    {
        /* sentinel-fill the whole object (no NULLs), re-set header */
        char *base = (char *)this;
        for (DWORD_PTR off = 0; off < sizeof(*this); off += 8) {
            if (off == (DWORD_PTR)((char *)&m_cRef - base))
                continue;
            *(DWORD_PTR *)(base + off) = (DWORD_PTR)this;
        }
        m_vtbl = s_factoryFace;
        m_cRef = 1;
        m_w1 = 0;
        m_w2 = 0;
        m_vtbl2 = s_factoryFace;
        m_vtbl3 = s_factoryFace;
        m_era = era; /* the sentinel fill clobbered it */
    }
    ~CProxyFactory() {}

    HRESULT QI(REFIID riid, void **ppv)
    {
        if (!ppv)
            return E_POINTER;
        *ppv = NULL;
        /* IUnknown / IClassFactory (both in the C000-...-46 family;
         * IsIUnknownFamily is Data1-agnostic, so it is robust to the
         * 1996 layer's Data1 shifting). */
        if (GuidEq(&riid, &IID_IUnknown) ||
            GuidEq(&riid, &IID_IClassFactory) ||
            IsIUnknownFamily(&riid)) {
            *ppv = (void *)this;
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG AddRef(void)
    {
        long v = m_cRef.fetch_add(1, std::memory_order_acquire) + 1;
        return (ULONG)v;
    }
    ULONG Release(void)
    {
        long prev = m_cRef.fetch_sub(1, std::memory_order_release);
        if (prev == 1)
            delete this;
        return (ULONG)(prev - 1);
    }
    HRESULT CreateInstance(void *pvOuter, REFIID riid, void **ppv)
    {
        if (!ppv)
            return E_POINTER;
        *ppv = NULL;
        if (pvOuter)
            return CLASS_E_NOAGGREGATION;
        Mark("MARK:fCI enter\n");
        Log("factory CreateInstance era=%d\n", m_era);
        LogGuid("  riid", &riid);
        CProxyGraph *p = new CProxyGraph(m_era);
        /* NO quartz creation here - it can NEVER work in this spot.
         * CreateInstance runs inside the outer activation, and a
         * direct DGCO into quartz fails while ANY activation is in
         * flight (0x80004002, every riid variant, in-place AND on a
         * fresh thread - verified 2026-11-23/24: qprobe4b,
         * graph_test runs; even in a PRIMED process, 2026-11-24).
         * Unified rule (all qprobe3/qprobe4/graph_test data):
         * a direct quartz DGCO succeeds iff (a) no activation is in
         * flight AND (b) the process is primed (a prior successful
         * DGCO) OR no layer-owned wrapper is alive. Inside
         * CreateInstance, condition (a) is never met. The graph is
         * therefore created LAZILY at the first real client method
         * (AddFilter/FindUnconnected/Connect/...), which runs
         * top-level, post-activation - where the DGCO works in a
         * primed process (qprobe3 step 6: top-level + wrapper alive
         * + primed -> S_OK). Failed in-flight DGCOs are harmless
         * (no un-priming, qprobe3 step 6 after a failed
         * in-activation attempt). In an unprimed process the lazy
         * DGCO fails and the wrapper degrades to no-ops (see
         * F26_MF*); priming player processes is the job of the
         * AppInit_Dlls load (PrimeQuartz). */
        HRESULT hr = p->QI(riid, ppv);
        MarkNum("MARK:fCI QI hr=", (long)hr);
        p->Release();
        Mark("MARK:fCI post-Release\n");
        Log("factory CreateInstance hr=0x%08X out=%p\n",
            (unsigned)hr, ppv ? *ppv : (void *)NULL);
        return hr;
    }
    HRESULT LockServer(int fLock)
    {
        (void)fLock;
        return S_OK;
    }

private:
    void *m_vtbl;
    void *m_self;
    std::atomic<long> m_cRef;
    unsigned short m_w1;
    unsigned short m_w2;
    void *m_vtbl2;
    void *m_vtbl3;
    void *m_pad40;
    wchar_t m_name[8];
    unsigned char m_tail[0x100]; /* sentinel-filled pad (size 0x140) */
    int m_era;                    /* ERA_1999 / ERA_2002 */
};

/* --------------------------- trampolines ---------------------------- */

static HRESULT STDMETHODCALLTYPE t_QI(void *s, REFIID r, void **p)
{ Mark("MARK:t_QI\n"); return ((CProxyGraph *)s)->QI(r, p); }
static ULONG STDMETHODCALLTYPE t_AddRef(void *s)
{ Mark("MARK:t_AddRef\n"); return ((CProxyGraph *)s)->AddRef(); }
static ULONG STDMETHODCALLTYPE t_Release(void *s)
{ Mark("MARK:t_Release\n"); return ((CProxyGraph *)s)->Release(); }

/* 1999 IFilterGraph + IGraphBuilder (forwarding) */
static HRESULT STDMETHODCALLTYPE t_AddFilter(void *s, void *f, const wchar_t *n)
{ return ((CProxyGraph *)s)->F_AddFilter((IBaseFilter *)f, n); }
static HRESULT STDMETHODCALLTYPE t_RemoveFilter(void *s, void *f)
{ return ((CProxyGraph *)s)->F_RemoveFilter((IBaseFilter *)f); }
static HRESULT STDMETHODCALLTYPE t_EnumFilters(void *s, void *e)
{ return ((CProxyGraph *)s)->F_EnumFilters((IEnumFilters **)e); }
static HRESULT STDMETHODCALLTYPE t_FindFilterByName(void *s, const wchar_t *n, void *f)
{ return ((CProxyGraph *)s)->F_FindFilterByName(n, (IBaseFilter **)f); }
static HRESULT STDMETHODCALLTYPE t_ConnectDirect(void *s, void *a, void *b, const void *mt)
{ return ((CProxyGraph *)s)->F_ConnectDirect((IPin *)a, (IPin *)b, (const AM_MEDIA_TYPE *)mt); }
static HRESULT STDMETHODCALLTYPE t_Reconnect(void *s, void *p)
{ return ((CProxyGraph *)s)->F_Reconnect((IPin *)p); }
static HRESULT STDMETHODCALLTYPE t_Disconnect(void *s, void *p)
{ return ((CProxyGraph *)s)->F_Disconnect((IPin *)p); }
static HRESULT STDMETHODCALLTYPE t_SetDefaultSyncSource(void *s)
{ return ((CProxyGraph *)s)->F_SetDefaultSyncSource(); }
static HRESULT STDMETHODCALLTYPE t_Connect(void *s, void *a, void *b)
{ return ((CProxyGraph *)s)->F_Connect((IPin *)a, (IPin *)b); }
static HRESULT STDMETHODCALLTYPE t_Render(void *s, void *p)
{ return ((CProxyGraph *)s)->F_Render((IPin *)p); }
static HRESULT STDMETHODCALLTYPE t_RenderFile(void *s, const wchar_t *f, const wchar_t *pl)
{ return ((CProxyGraph *)s)->F_RenderFile(f, pl); }
static HRESULT STDMETHODCALLTYPE t_AddSourceFilter(void *s, const wchar_t *f, const wchar_t *n, void *pf)
{ return ((CProxyGraph *)s)->F_AddSourceFilter(f, n, (IBaseFilter **)pf); }
static HRESULT STDMETHODCALLTYPE t_SetLogFile(void *s, DWORD_PTR h)
{ return ((CProxyGraph *)s)->F_SetLogFile(h); }
static HRESULT STDMETHODCALLTYPE t_Abort(void *s)
{ return ((CProxyGraph *)s)->F_Abort(); }
static HRESULT STDMETHODCALLTYPE t_ShouldOperationContinue(void *s)
{ return ((CProxyGraph *)s)->F_ShouldOperationContinue(); }

/* 2002+ SELF-CONTAINED face slots (standard 21-slot 2002
 * IGraphBuilder layout). These drive the face's OWN filter list
 * (F26_* methods); they never touch a quartz graph. */
static HRESULT STDMETHODCALLTYPE t26_AddFilter(void *s, void *f, const wchar_t *n)
{ return ((CProxyGraph *)s)->F26_AddFilter((IBaseFilter2002 *)f, n); }
static HRESULT STDMETHODCALLTYPE t26_RemoveFilter(void *s, void *f)
{ return ((CProxyGraph *)s)->F26_RemoveFilter((IBaseFilter2002 *)f); }
static HRESULT STDMETHODCALLTYPE t26_EnumFilters(void *s, void *e)
{ return ((CProxyGraph *)s)->F26_EnumFilters((IEnumFilters **)e); }
static HRESULT STDMETHODCALLTYPE t26_FindFilterByName(void *s, const wchar_t *n, void *f)
{ return ((CProxyGraph *)s)->F26_FindFilterByName(n, (IBaseFilter2002 **)f); }
static HRESULT STDMETHODCALLTYPE t26_ConnectDirect(void *s, void *a, void *b,
                                                   const void *mt)
{ return ((CProxyGraph *)s)->F26_ConnectDirect((IPin *)a, (IPin *)b,
                                                (const AM_MEDIA_TYPE *)mt); }
static HRESULT STDMETHODCALLTYPE t26_Reconnect(void *s, void *p)
{ return ((CProxyGraph *)s)->F26_Reconnect((IPin *)p); }
static HRESULT STDMETHODCALLTYPE t26_Disconnect(void *s, void *p)
{ return ((CProxyGraph *)s)->F26_Disconnect((IPin *)p); }
/* slot 15: the 5-arg CAUUID FindPin (the CAUUIDs are unused: this
 * camera exposes one format per pin) */
static HRESULT STDMETHODCALLTYPE t26_FindPin(void *s, void *a, void *b,
                                             void *c, int d, void **pp)
{ (void)a; (void)b;
  return ((CProxyGraph *)s)
           ->FindPin2002((IPin *)c, (PIN_DIRECTION)d, (IPin **)pp); }
/* slot 16: the 3-arg FindPinByName (name, direction, pin) */
static HRESULT STDMETHODCALLTYPE t26_FindPinByName(void *s, const wchar_t *n,
                                                   int d, void **pp)
{ return ((CProxyGraph *)s)->FindPinByName(n, (PIN_DIRECTION)d, (IPin **)pp); }
/* Self-contained stubs: there is NO real graph behind the 2002 face.
 * The S_OK ones are state-management calls a failure would abort on;
 * the E_NOTIMPL ones are file/position methods a webcam-capture
 * session never uses. */
static HRESULT STDMETHODCALLTYPE t26_stubSOK(void *s)
{ (void)s; return S_OK; }
static HRESULT STDMETHODCALLTYPE t26_stubNI(void *s)
{ (void)s;
  Log("2002 self-contained: render/file method (no file support)\n");
  return E_NOTIMPL; }

/* 2002+ IMediaFilter face slots */
static HRESULT STDMETHODCALLTYPE t26_MFStop(void *s)
{ return ((CProxyGraph *)s)->F26_MFStop(); }
static HRESULT STDMETHODCALLTYPE t26_MFPause(void *s)
{ return ((CProxyGraph *)s)->F26_MFPause(); }
static HRESULT STDMETHODCALLTYPE t26_MFRun(void *s, REFERENCE_TIME t)
{ return ((CProxyGraph *)s)->F26_MFRun(t); }
static HRESULT STDMETHODCALLTYPE t26_MFGetPreroll(void *s, ULONG *a, ULONG *b)
{ return ((CProxyGraph *)s)->F26_MFGetPreroll(a, b); }
static HRESULT STDMETHODCALLTYPE t26_MFGetState(void *s, DWORD ms, int *st)
{ return ((CProxyGraph *)s)->F26_MFGetState(ms, st); }

/* 2002+ IMediaControl face slots (self-contained transport) */
static HRESULT STDMETHODCALLTYPE t26_MCStop(void *s)
{ return ((CProxyGraph *)s)->F26_MCStop(); }
static HRESULT STDMETHODCALLTYPE t26_MCPause(void *s)
{ return ((CProxyGraph *)s)->F26_MCPause(); }
static HRESULT STDMETHODCALLTYPE t26_MCRun(void *s, REFERENCE_TIME t)
{ return ((CProxyGraph *)s)->F26_MCRun(t); }
static HRESULT STDMETHODCALLTYPE t26_MCGetPosition(void *s, long long *p)
{ return ((CProxyGraph *)s)->F26_MCGetPosition(p); }
static HRESULT STDMETHODCALLTYPE t26_MCSetPosition(void *s, long long p)
{ return ((CProxyGraph *)s)->F26_MCSetPosition(p); }
static HRESULT STDMETHODCALLTYPE t26_MCGetDuration(void *s, long long *p)
{ return ((CProxyGraph *)s)->F26_MCGetDuration(p); }
static HRESULT STDMETHODCALLTYPE t26_MCGetRate(void *s, float *r)
{ return ((CProxyGraph *)s)->F26_MCGetRate(r); }
static HRESULT STDMETHODCALLTYPE t26_MCSetRate(void *s, float r)
{ return ((CProxyGraph *)s)->F26_MCSetRate(r); }
static HRESULT STDMETHODCALLTYPE t26_MCGetPositions(void *s, long long *a,
                                                    long long *b)
{ return ((CProxyGraph *)s)->F26_MCGetPositions(a, b); }
static HRESULT STDMETHODCALLTYPE t26_MCCurrentPosition(void *s, long long *p)
{ return ((CProxyGraph *)s)->F26_MCCurrentPosition(p); }
static HRESULT STDMETHODCALLTYPE t26_MCGetAvailable(void *s, long long *a,
                                                    long long *b)
{ return ((CProxyGraph *)s)->F26_MCGetAvailable(a, b); }
static HRESULT STDMETHODCALLTYPE t26_MCGetLength(void *s, long long *p)
{ return ((CProxyGraph *)s)->F26_MCGetLength(p); }
static HRESULT STDMETHODCALLTYPE t26_MCGetRateRanges(void *s, float *a,
                                                     float *b)
{ return ((CProxyGraph *)s)->F26_MCGetRateRanges(a, b); }

/* 2002 FACE object slots: same method set as the 2002 face vtables,
 * but `this` is a CProxyFace - slots 0-2 are the face's own
 * QI/AddRef/Release, slots 3+ forward to the face's OWNER. (The
 * primary t_* trampolines cannot be reused: they would interpret the
 * face's memory as a CProxyGraph.) */
static HRESULT STDMETHODCALLTYPE tf_QI(void *s, REFIID r, void **p)
{ return ((CProxyFace *)s)->QI(r, p); }
static ULONG STDMETHODCALLTYPE tf_AddRef(void *s)
{ return ((CProxyFace *)s)->AddRef(); }
static ULONG STDMETHODCALLTYPE tf_Release(void *s)
{ return ((CProxyFace *)s)->Release(); }
static HRESULT STDMETHODCALLTYPE tf_FindUnconnected(void *s, int dir, void **pp)
{ return ((CProxyFace *)s)
           ->Ow()->FindUnconnected((PIN_DIRECTION)dir, (IPin **)pp); }
static HRESULT STDMETHODCALLTYPE tf_FindPin(void *s, void *a, void *b,
                                            void *c, int d, void **pp)
{ return ((CProxyFace *)s)
           ->Ow()->FindPin2002((IPin *)c, (PIN_DIRECTION)d, (IPin **)pp); }
static HRESULT STDMETHODCALLTYPE tf_FindPinByName(void *s, const wchar_t *n,
                                                  int d, void **pp)
{ return ((CProxyFace *)s)->Ow()
           ->FindPinByName(n, (PIN_DIRECTION)d, (IPin **)pp); }
/* 2002 IGraphBuilder slots on a face object (owner forwarding,
 * self-contained: the owner's F26_* methods, never a quartz graph) */
static HRESULT STDMETHODCALLTYPE tf_AddFilter(void *s, void *f,
                                              const wchar_t *n)
{ return ((CProxyFace *)s)->Ow()->F26_AddFilter((IBaseFilter2002 *)f, n); }
static HRESULT STDMETHODCALLTYPE tf_RemoveFilter(void *s, void *f)
{ return ((CProxyFace *)s)->Ow()->F26_RemoveFilter((IBaseFilter2002 *)f); }
static HRESULT STDMETHODCALLTYPE tf_EnumFilters(void *s, void *e)
{ return ((CProxyFace *)s)->Ow()->F26_EnumFilters((IEnumFilters **)e); }
static HRESULT STDMETHODCALLTYPE tf_FindFilterByName(void *s, const wchar_t *n,
                                                     void *f)
{ return ((CProxyFace *)s)->Ow()
           ->F26_FindFilterByName(n, (IBaseFilter2002 **)f); }
static HRESULT STDMETHODCALLTYPE tf_ConnectDirect(void *s, void *a, void *b,
                                                  const void *mt)
{ return ((CProxyFace *)s)->Ow()->F26_ConnectDirect((IPin *)a, (IPin *)b,
                                                     (const AM_MEDIA_TYPE *)mt); }
static HRESULT STDMETHODCALLTYPE tf_Reconnect(void *s, void *p)
{ return ((CProxyFace *)s)->Ow()->F26_Reconnect((IPin *)p); }
static HRESULT STDMETHODCALLTYPE tf_Disconnect(void *s, void *p)
{ return ((CProxyFace *)s)->Ow()->F26_Disconnect((IPin *)p); }
static HRESULT STDMETHODCALLTYPE tf_MFStop(void *s)
{ return ((CProxyFace *)s)->Ow()->F26_MFStop(); }
static HRESULT STDMETHODCALLTYPE tf_MFPause(void *s)
{ return ((CProxyFace *)s)->Ow()->F26_MFPause(); }
static HRESULT STDMETHODCALLTYPE tf_MFRun(void *s, REFERENCE_TIME t)
{ return ((CProxyFace *)s)->Ow()->F26_MFRun(t); }
static HRESULT STDMETHODCALLTYPE tf_MFGetPreroll(void *s, ULONG *a, ULONG *b)
{ return ((CProxyFace *)s)->Ow()->F26_MFGetPreroll(a, b); }
static HRESULT STDMETHODCALLTYPE tf_MFGetState(void *s, DWORD ms, int *st)
{ return ((CProxyFace *)s)->Ow()->F26_MFGetState(ms, st); }
static HRESULT STDMETHODCALLTYPE tf_MCStop(void *s)
{ return ((CProxyFace *)s)->Ow()->F26_MCStop(); }
static HRESULT STDMETHODCALLTYPE tf_MCPause(void *s)
{ return ((CProxyFace *)s)->Ow()->F26_MCPause(); }
static HRESULT STDMETHODCALLTYPE tf_MCRun(void *s, REFERENCE_TIME t)
{ return ((CProxyFace *)s)->Ow()->F26_MCRun(t); }
static HRESULT STDMETHODCALLTYPE tf_MCGetPosition(void *s, long long *p)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetPosition(p); }
static HRESULT STDMETHODCALLTYPE tf_MCSetPosition(void *s, long long p)
{ return ((CProxyFace *)s)->Ow()->F26_MCSetPosition(p); }
static HRESULT STDMETHODCALLTYPE tf_MCGetDuration(void *s, long long *p)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetDuration(p); }
static HRESULT STDMETHODCALLTYPE tf_MCGetRate(void *s, float *r)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetRate(r); }
static HRESULT STDMETHODCALLTYPE tf_MCSetRate(void *s, float r)
{ return ((CProxyFace *)s)->Ow()->F26_MCSetRate(r); }
static HRESULT STDMETHODCALLTYPE tf_MCGetPositions(void *s, long long *a,
                                                   long long *b)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetPositions(a, b); }
static HRESULT STDMETHODCALLTYPE tf_MCCurrentPosition(void *s, long long *p)
{ return ((CProxyFace *)s)->Ow()->F26_MCCurrentPosition(p); }
static HRESULT STDMETHODCALLTYPE tf_MCGetAvailable(void *s, long long *a,
                                                   long long *b)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetAvailable(a, b); }
static HRESULT STDMETHODCALLTYPE tf_MCGetLength(void *s, long long *p)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetLength(p); }
static HRESULT STDMETHODCALLTYPE tf_MCGetRateRanges(void *s, float *a, float *b)
{ return ((CProxyFace *)s)->Ow()->F26_MCGetRateRanges(a, b); }

/* 2002 IGraphBuilder/IGraphBuilder2 slots */
static HRESULT STDMETHODCALLTYPE t_FindPin2002(void *s, const wchar_t *n, int dir, void **pp)
{ return ((CProxyGraph *)s)->FindPinByName(n, (PIN_DIRECTION)dir, (IPin **)pp); }
static HRESULT STDMETHODCALLTYPE t_CreateRenderPointers(void *s, void *a, void *b)
{ (void)s; (void)a; (void)b; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE t_SetDefaultRenderer(void *s, int f)
{ (void)s; (void)f; return S_OK; }
static HRESULT STDMETHODCALLTYPE t_RenderStream(void *s, const void *a, const void *b,
                                                void *c, const void *d, void *e)
{ (void)s; (void)a; (void)b; (void)c; (void)d; (void)e; return E_NOTIMPL; }
/* 2002 IGraphBuilder2::RenderStream (AM_MEDIA_TYPE*, IPin*, IPin*):
 * render the source pin to the dest (renderer) pin - a plain pin
 * connect (the 1996 layer translates it to 1996). Does not touch
 * `s`, so it is safe on both the wrapper and a face object. */
static HRESULT STDMETHODCALLTYPE t26_RenderStream(void *s, const void *mt,
                                                 void *a, void *b)
{
    (void)s;
    IPin *src = (IPin *)a;
    IPin *dst = (IPin *)b;
    if (!src || !dst)
        return E_POINTER;
    AM_MEDIA_TYPE local1999;
    const AM_MEDIA_TYPE *pmt = (const AM_MEDIA_TYPE *)mt;
    if (mt) {
        /* 2002 client wrote the type in the 2002 layout; the 2002
         * wrapper pins pass it straight through to the 1999 pins, so
         * translate it to the 1999 layout first. */
        FGMT2002 c2002;
        memcpy(&c2002, mt, sizeof(c2002));
        F26_Type2002to1999(&c2002, &local1999);
        pmt = &local1999;
    }
    Log("2002 self-contained: RenderStream src=%p dst=%p mt=%p\n",
        (void *)src, (void *)dst, (const void *)mt);
    return src->Connect(dst, pmt);
}

/* IFindPin slots */
static HRESULT STDMETHODCALLTYPE t_FindUnconnected(void *s, int dir, void **pp)
{ return ((CProxyGraph *)s)->FindUnconnected((PIN_DIRECTION)dir, (IPin **)pp); }
static HRESULT STDMETHODCALLTYPE t_FindPinCA(void *s, void *a, void *b, void *c,
                                             int d, void **pp)
{ (void)s; (void)a; (void)b; (void)c; (void)d; (void)pp; return E_NOTIMPL; }

/* IClassFactory slots (the factory object) */
static HRESULT STDMETHODCALLTYPE f_QI(void *s, REFIID r, void **p)
{ return ((CProxyFactory *)s)->QI(r, p); }
static ULONG STDMETHODCALLTYPE f_AddRef(void *s)
{ return ((CProxyFactory *)s)->AddRef(); }
static ULONG STDMETHODCALLTYPE f_Release(void *s)
{ return ((CProxyFactory *)s)->Release(); }
static HRESULT STDMETHODCALLTYPE f_CreateInstance(void *s, void *outer,
                                                  REFIID r, void **p)
{ return ((CProxyFactory *)s)->CreateInstance(outer, r, p); }
static HRESULT STDMETHODCALLTYPE f_LockServer(void *s, int lock)
{ return ((CProxyFactory *)s)->LockServer(lock); }

/* ------------------------------ vtables ----------------------------- */

/* 1999 face: IUnknown(3) + IFilterGraph(8) + IGraphBuilder(7) = 18
 * documented slots, padded to 256. The 1996 runtime's post-construction
 * phase calls vtable slots PAST slot 17: the real 1996 CFilterGraph
 * vtable is a flat 128+ entry concatenation of all the object's
 * interface faces (fgdump4, 2026-11-23). An 18-slot vtable has heap
 * garbage at slot 18+; a post-construction call there jumps to a
 * random address -> 0xC0000005. The pad slots hold a logging stub so
 * we can see which slots the runtime touches. */
static void *vtbl_proxy1999[256];

/* Identifies its own slot by address within vtbl_proxy1999 */
static HRESULT STDMETHODCALLTYPE fgFacePad(void *s)
{
    (void)s;
    char *a = (char *)&fgFacePad;
    char *b = (char *)vtbl_proxy1999;
    int slot = -1;
    if (a >= b && a < b + 256 * 8)
        slot = (int)(a - b) / 8;
    Log("1999 face PAD slot %d called\n", slot);
    return E_NOTIMPL;
}

static void init_proxy1999_face(void)
{
    vtbl_proxy1999[0] = (void *)&t_QI;
    vtbl_proxy1999[1] = (void *)&t_AddRef;
    vtbl_proxy1999[2] = (void *)&t_Release;
    vtbl_proxy1999[3] = (void *)&t_AddFilter;
    vtbl_proxy1999[4] = (void *)&t_RemoveFilter;
    vtbl_proxy1999[5] = (void *)&t_EnumFilters;
    vtbl_proxy1999[6] = (void *)&t_FindFilterByName;
    vtbl_proxy1999[7] = (void *)&t_ConnectDirect;
    vtbl_proxy1999[8] = (void *)&t_Reconnect;
    vtbl_proxy1999[9] = (void *)&t_Disconnect;
    vtbl_proxy1999[10] = (void *)&t_SetDefaultSyncSource;
    vtbl_proxy1999[11] = (void *)&t_Connect;
    vtbl_proxy1999[12] = (void *)&t_Render;
    vtbl_proxy1999[13] = (void *)&t_RenderFile;
    vtbl_proxy1999[14] = (void *)&t_AddSourceFilter;
    vtbl_proxy1999[15] = (void *)&t_SetLogFile;
    vtbl_proxy1999[16] = (void *)&t_Abort;
    vtbl_proxy1999[17] = (void *)&t_ShouldOperationContinue;
    for (int i = 18; i < 256; i++)
        vtbl_proxy1999[i] = (void *)&fgFacePad;
}

/* ------------------- 2002+ faces (the players) ---------------------- */
/* 2002+ IGraphBuilder: the STANDARD 2002 21-slot layout (0..20),
 * padded to 256. This is the layout the real 2002+-built players
 * (VLC/MPC-BE) address - verified against their call pattern
 * 2026-11-24 (their AddFilter arrives at slot 3, FindUnconnected at
 * slot 14). NO SetFilterGraph/GetFilterGraph, NO 2-arg Connect.
 * (The array itself is declared at the top of the file; the
 * constructor references it for the ERA_2002 default face.)
 * Slot map:
 *   3  AddFilter             self-contained (own filter list)
 *   4  RemoveFilter          self-contained
 *   5  EnumFilters           E_NOTIMPL (not needed by capture flow)
 *   6  FindFilterByName      self-contained
 *   7  ConnectDirect         self-contained (2002 pin Connect)
 *   8  Reconnect             self-contained (no-op S_OK)
 *   9  Disconnect            self-contained (2002 pin Disconnect)
 *  10  SetDefaultSyncSource  stub S_OK (no graph to sync)
 *  11  SetLogFile            stub S_OK
 *  12  Abort                 stub S_OK
 *  13  ShouldOperationContinue  stub S_OK (keep going)
 *  14  FindUnconnected       self-contained (filter list walk)
 *  15  FindPin               self-contained (5-arg CAUUID form)
 *  16  FindPinByName         self-contained (3-arg form)
 *  17  RenderFile            E_NOTIMPL (no file support)
 *  18  RenderPosition        E_NOTIMPL
 *  19  Render                E_NOTIMPL
 *  20  AddSourceFilter       E_NOTIMPL
 * 21..255 pad (1996 layer post-construction probes) */
static void init_proxy2002_gb(void)
{
    vtbl_2002_gb[0]  = (void *)&t_QI;
    vtbl_2002_gb[1]  = (void *)&t_AddRef;
    vtbl_2002_gb[2]  = (void *)&t_Release;
    vtbl_2002_gb[3]  = (void *)&t26_AddFilter;
    vtbl_2002_gb[4]  = (void *)&t26_RemoveFilter;
    vtbl_2002_gb[5]  = (void *)&t26_EnumFilters;
    vtbl_2002_gb[6]  = (void *)&t26_FindFilterByName;
    vtbl_2002_gb[7]  = (void *)&t26_ConnectDirect;
    vtbl_2002_gb[8]  = (void *)&t26_Reconnect;
    vtbl_2002_gb[9]  = (void *)&t26_Disconnect;
    vtbl_2002_gb[10] = (void *)&t26_stubSOK;
    vtbl_2002_gb[11] = (void *)&t26_stubSOK;
    vtbl_2002_gb[12] = (void *)&t26_stubSOK;
    vtbl_2002_gb[13] = (void *)&t26_stubSOK;
    vtbl_2002_gb[14] = (void *)&t_FindUnconnected;
    vtbl_2002_gb[15] = (void *)&t26_FindPin;
    vtbl_2002_gb[16] = (void *)&t26_FindPinByName;
    vtbl_2002_gb[17] = (void *)&t26_stubNI;
    vtbl_2002_gb[18] = (void *)&t26_stubNI;
    vtbl_2002_gb[19] = (void *)&t26_stubNI;
    vtbl_2002_gb[20] = (void *)&t26_stubNI;
    for (int i = 21; i < 256; i++)
        vtbl_2002_gb[i] = (void *)&fgFacePad;
}

/* 2002+ IFindPin (STANDARD 2002 layout): IUnknown(3) +
 * FindUnconnected(3) + FindPin(4, 5-arg CAUUID form) +
 * FindPinByName(5, 3-arg form) = 6 slots, padded to 256. */
static void *vtbl_2002_findpin[256];
static void init_proxy2002_findpin(void)
{
    vtbl_2002_findpin[0] = (void *)&t_QI;
    vtbl_2002_findpin[1] = (void *)&t_AddRef;
    vtbl_2002_findpin[2] = (void *)&t_Release;
    vtbl_2002_findpin[3] = (void *)&t_FindUnconnected;
    vtbl_2002_findpin[4] = (void *)&t26_FindPin;
    vtbl_2002_findpin[5] = (void *)&t26_FindPinByName;
    for (int i = 6; i < 256; i++)
        vtbl_2002_findpin[i] = (void *)&fgFacePad;
}

/* 2002+ IGraphBuilder2 (STANDARD 2002 layout) = IGraphBuilder
 * (slots 0..20, identical to vtbl_2002_gb, self-contained) +
 * CreateRenderPointers(20) + SetDefaultRenderer(21) +
 * RenderStream(22) + FindPin(23, 5-arg) + FindPinByName(24, 3-arg),
 * padded to 256. (The 19-slot vtbl_proxy2002 is the 1999-era variant
 * kept for ERA_1999 wrappers; a 2002+ client expects THIS layout.) */
static void *vtbl_2002_igb2[256];
static void init_proxy2002_igb2(void)
{
    int i;
    for (i = 0; i < 21; i++)
        vtbl_2002_igb2[i] = vtbl_2002_gb[i];
    vtbl_2002_igb2[20] = (void *)&t_CreateRenderPointers;
    vtbl_2002_igb2[21] = (void *)&t_SetDefaultRenderer;
    vtbl_2002_igb2[22] = (void *)&t26_RenderStream;
    vtbl_2002_igb2[23] = (void *)&t26_FindPin;
    vtbl_2002_igb2[24] = (void *)&t26_FindPinByName;
    for (i = 25; i < 256; i++)
        vtbl_2002_igb2[i] = (void *)&fgFacePad;
}

/* 2002+ IMediaFilter (IUnknown-based): 8 slots, padded to 256.
 * Stop=3 -> 1999 slot 7, Pause=4 -> 8, Run=5 -> 9,
 * GetPrerollTimes=6 -> synthesized 0/0, GetState=7 -> 1999 slot 10. */
static void *vtbl_2002_mf[256];
static void init_proxy2002_mf(void)
{
    vtbl_2002_mf[0] = (void *)&t_QI;
    vtbl_2002_mf[1] = (void *)&t_AddRef;
    vtbl_2002_mf[2] = (void *)&t_Release;
    vtbl_2002_mf[3] = (void *)&t26_MFStop;
    vtbl_2002_mf[4] = (void *)&t26_MFPause;
    vtbl_2002_mf[5] = (void *)&t26_MFRun;
    vtbl_2002_mf[6] = (void *)&t26_MFGetPreroll;
    vtbl_2002_mf[7] = (void *)&t26_MFGetState;
    for (int i = 8; i < 256; i++)
        vtbl_2002_mf[i] = (void *)&fgFacePad;
}

/* 2002 secondary FACE vtables: the 2002 face layout with slots 0-2
 * replaced by the FACE's own QI/AddRef/Release (slots 3+ forward to
 * the owner via the tf_* trampolines). Built by copying the 2002
 * face vtable and patching slots 0-2, so the two never drift apart.
 * Must run after the corresponding 2002 face init above. */
static void init_proxy2002_findpin_face(void)
{
    memcpy(vtbl_2002_findpin_face, vtbl_2002_findpin,
           sizeof(vtbl_2002_findpin_face));
    vtbl_2002_findpin_face[0] = (void *)&tf_QI;
    vtbl_2002_findpin_face[1] = (void *)&tf_AddRef;
    vtbl_2002_findpin_face[2] = (void *)&tf_Release;
    /* A face object's `this` is a CProxyFace: slots 3+ MUST use the
     * tf_* owner-forwarding trampolines (the t_* ones would read the
     * face's memory as a CProxyGraph and fail its side-table lookup). */
    vtbl_2002_findpin_face[3] = (void *)&tf_FindUnconnected;
    vtbl_2002_findpin_face[4] = (void *)&tf_FindPin;
    vtbl_2002_findpin_face[5] = (void *)&tf_FindPinByName;
}
static void init_proxy2002_igb2_face(void)
{
    memcpy(vtbl_2002_igb2_face, vtbl_2002_igb2,
           sizeof(vtbl_2002_igb2_face));
    vtbl_2002_igb2_face[0] = (void *)&tf_QI;
    vtbl_2002_igb2_face[1] = (void *)&tf_AddRef;
    vtbl_2002_igb2_face[2] = (void *)&tf_Release;
    /* A face object's `this` is a CProxyFace: every slot that reads
     * `s` MUST use the tf_* owner-forwarding trampolines. */
    vtbl_2002_igb2_face[3] = (void *)&tf_AddFilter;
    vtbl_2002_igb2_face[4] = (void *)&tf_RemoveFilter;
    vtbl_2002_igb2_face[5] = (void *)&tf_EnumFilters;
    vtbl_2002_igb2_face[6] = (void *)&tf_FindFilterByName;
    vtbl_2002_igb2_face[7] = (void *)&tf_ConnectDirect;
    vtbl_2002_igb2_face[8] = (void *)&tf_Reconnect;
    vtbl_2002_igb2_face[9] = (void *)&tf_Disconnect;
    /* slots 10-13 (sync/log/abort/should-continue) and 17-19
     * (render/file) are the t26 stubs: they do not touch `s`. */
    vtbl_2002_igb2_face[14] = (void *)&tf_FindUnconnected;
    vtbl_2002_igb2_face[15] = (void *)&tf_FindPin;
    vtbl_2002_igb2_face[16] = (void *)&tf_FindPinByName;
    /* slots 20-22 (CreateRenderPointers / SetDefaultRenderer /
     * RenderStream) do not touch `s` - safe on the face object. */
    vtbl_2002_igb2_face[23] = (void *)&tf_FindPin;
    vtbl_2002_igb2_face[24] = (void *)&tf_FindPinByName;
}
static void init_proxy2002_mf_face(void)
{
    memcpy(vtbl_2002_mf_face, vtbl_2002_mf,
           sizeof(vtbl_2002_mf_face));
    vtbl_2002_mf_face[0] = (void *)&tf_QI;
    vtbl_2002_mf_face[1] = (void *)&tf_AddRef;
    vtbl_2002_mf_face[2] = (void *)&tf_Release;
    vtbl_2002_mf_face[3] = (void *)&tf_MFStop;
    vtbl_2002_mf_face[4] = (void *)&tf_MFPause;
    vtbl_2002_mf_face[5] = (void *)&tf_MFRun;
    vtbl_2002_mf_face[6] = (void *)&tf_MFGetPreroll;
    vtbl_2002_mf_face[7] = (void *)&tf_MFGetState;
}

/* 2002+ IMediaControl (IUnknown-based): 13 methods, 16 slots, padded. */
static void *vtbl_2002_mc[256];
static void init_proxy2002_mc(void)
{
    vtbl_2002_mc[0]  = (void *)&t_QI;
    vtbl_2002_mc[1]  = (void *)&t_AddRef;
    vtbl_2002_mc[2]  = (void *)&t_Release;
    vtbl_2002_mc[3]  = (void *)&t26_MCStop;
    vtbl_2002_mc[4]  = (void *)&t26_MCPause;
    vtbl_2002_mc[5]  = (void *)&t26_MCRun;
    vtbl_2002_mc[6]  = (void *)&t26_MCGetPosition;
    vtbl_2002_mc[7]  = (void *)&t26_MCSetPosition;
    vtbl_2002_mc[8]  = (void *)&t26_MCGetDuration;
    vtbl_2002_mc[9]  = (void *)&t26_MCGetRate;
    vtbl_2002_mc[10] = (void *)&t26_MCSetRate;
    vtbl_2002_mc[11] = (void *)&t26_MCGetPositions;
    vtbl_2002_mc[12] = (void *)&t26_MCCurrentPosition;
    vtbl_2002_mc[13] = (void *)&t26_MCGetAvailable;
    vtbl_2002_mc[14] = (void *)&t26_MCGetLength;
    vtbl_2002_mc[15] = (void *)&t26_MCGetRateRanges;
    for (int i = 16; i < 256; i++)
        vtbl_2002_mc[i] = (void *)&fgFacePad;
}
static void init_proxy2002_mc_face(void)
{
    memcpy(vtbl_2002_mc_face, vtbl_2002_mc,
           sizeof(vtbl_2002_mc_face));
    vtbl_2002_mc_face[0]  = (void *)&tf_QI;
    vtbl_2002_mc_face[1]  = (void *)&tf_AddRef;
    vtbl_2002_mc_face[2]  = (void *)&tf_Release;
    vtbl_2002_mc_face[3]  = (void *)&tf_MCStop;
    vtbl_2002_mc_face[4]  = (void *)&tf_MCPause;
    vtbl_2002_mc_face[5]  = (void *)&tf_MCRun;
    vtbl_2002_mc_face[6]  = (void *)&tf_MCGetPosition;
    vtbl_2002_mc_face[7]  = (void *)&tf_MCSetPosition;
    vtbl_2002_mc_face[8]  = (void *)&tf_MCGetDuration;
    vtbl_2002_mc_face[9]  = (void *)&tf_MCGetRate;
    vtbl_2002_mc_face[10] = (void *)&tf_MCSetRate;
    vtbl_2002_mc_face[11] = (void *)&tf_MCGetPositions;
    vtbl_2002_mc_face[12] = (void *)&tf_MCCurrentPosition;
    vtbl_2002_mc_face[13] = (void *)&tf_MCGetAvailable;
    vtbl_2002_mc_face[14] = (void *)&tf_MCGetLength;
    vtbl_2002_mc_face[15] = (void *)&tf_MCGetRateRanges;
}

/* 2002 face: IUnknown(3) + IFilterGraph(8) + IGraphBuilder(6) +
 * IGraphBuilder2(2) = 19. Slots 14-16 differ from the 1999 layout:
 * FindPin / CreateRenderPointers / SetDefaultRenderer. */
static void *vtbl_proxy2002[19] = {
    (void *)&t_QI, (void *)&t_AddRef, (void *)&t_Release,
    (void *)&t_AddFilter, (void *)&t_RemoveFilter, (void *)&t_EnumFilters,
    (void *)&t_FindFilterByName, (void *)&t_ConnectDirect, (void *)&t_Reconnect,
    (void *)&t_Disconnect, (void *)&t_SetDefaultSyncSource,
    (void *)&t_Connect, (void *)&t_Render, (void *)&t_RenderFile,
    (void *)&t_FindPin2002, (void *)&t_CreateRenderPointers,
    (void *)&t_SetDefaultRenderer,
    (void *)&t_RenderStream, (void *)&t_ConnectDirect
};

/* IFindPin: IUnknown(3) + FindUnconnected + FindPin = 5 */
static void *vtbl_findpin[5] = {
    (void *)&t_QI, (void *)&t_AddRef, (void *)&t_Release,
    (void *)&t_FindUnconnected, (void *)&t_FindPinCA
};

/* IClassFactory: IUnknown(3) + CreateInstance + LockServer = 5,
 * padded to 256 (the 1996 layer may probe past slot 4). */
static void *vtbl_factory[256];
static void init_factory_face(void)
{
    vtbl_factory[0] = (void *)&f_QI;
    vtbl_factory[1] = (void *)&f_AddRef;
    vtbl_factory[2] = (void *)&f_Release;
    vtbl_factory[3] = (void *)&f_CreateInstance;
    vtbl_factory[4] = (void *)&f_LockServer;
    for (int i = 5; i < 256; i++)
        vtbl_factory[i] = (void *)&fgFacePad;
}

/* ---------------------------- CProxyGraph --------------------------- */

HRESULT CProxyGraph::QI(REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    Mark("MARK:QI enter\n");
    {
        static int qiN = 0;
        qiN++;
        Log("QI #%d enter\n", qiN);
    }
    LogGuid("QI riid", &riid);
    FGGUID snap;
    memcpy(&snap, &riid, sizeof(FGGUID));
    Log("eq: unk=%d family=%d fg=%d gb=%d gb2=%d fp=%d snap1=%08X\n",
        GuidEq(&riid, &IID_IUnknown),
        IsIUnknownFamily(&riid),
        GuidEqLoose(&riid, &IID_IFilterGraph),
        GuidEqLoose(&riid, &IID_IGraphBuilder),
        GuidEqLoose(&riid, &IID_IGraphBuilder2),
        GuidEqLoose(&riid, &IID_IFindPin),
        snap.Data1);
    ProxyState *stEra = PS(this);
    int era = stEra ? stEra->era : ERA_1999;
    if (era == ERA_2002) {
        /* 2002+ face. The 1996 layer's post-activation verification
         * QI (zeroed/stale riid) arrives BEFORE the client's own QIs,
         * so mapping the IUnknown family to the primary (GB) face is
         * safe and mirrors the 1999 behavior. */
        if (GuidEq(&riid, &IID_AllZero) ||
            GuidEq(&riid, &IID_IUnknown) ||
            IsIUnknownFamily(&riid) ||
            GuidEqLoose(&riid, &IID_IFilterGraph) ||
            GuidEqLoose(&riid, &IID_IGraphBuilder)) {
            Log("QI -> 2002 GB face\n");
            *ppv = (void *)this;
            m_vtbl = vtbl_2002_gb;
            AddRef();
            return S_OK;
        }
        /* 2002 secondary faces: their OWN objects (root cause C -
         * the in-place vtable swap made every other pointer the
         * client holds land on the swapped vtable: a 2002 client
         * keeps IGraphBuilder + IMediaControl + IVideoWindow in
         * parallel). The primary stays on the 2002-GB vtable. */
        if (GuidEqLoose(&riid, &IID_IFindPin)) {
            Log("QI -> 2002 IFindPin FACE\n");
            CProxyFace *face = GetOrCreateFace(FACE_FINDPIN);
            if (!face)
                return E_FAIL;
            *ppv = (void *)face;
            return S_OK;
        }
        if (GuidEqLoose(&riid, &IID_IGraphBuilder2)) {
            Log("QI -> 2002 IGraphBuilder2 FACE\n");
            CProxyFace *face = GetOrCreateFace(FACE_IGB2);
            if (!face)
                return E_FAIL;
            *ppv = (void *)face;
            return S_OK;
        }
        if (GuidEqLoose(&riid, &IID_IMediaFilter)) {
            Log("QI -> 2002 IMediaFilter FACE\n");
            CProxyFace *face = GetOrCreateFace(FACE_MF);
            if (!face)
                return E_FAIL;
            *ppv = (void *)face;
            return S_OK;
        }
        if (GuidEqLoose(&riid, &IID_IMediaControl) ||
            GuidEqLoose(&riid, &IID_IMediaControlStd)) {
            Log("QI -> 2002 IMediaControl FACE\n");
            CProxyFace *face = GetOrCreateFace(FACE_MC);
            if (!face)
                return E_FAIL;
            *ppv = (void *)face;
            return S_OK;
        }
    } else {
        if (GuidEq(&riid, &IID_AllZero) ||
            GuidEq(&riid, &IID_IUnknown) ||
            IsIUnknownFamily(&riid) ||
            GuidEqLoose(&riid, &IID_IFilterGraph) ||
            GuidEqLoose(&riid, &IID_IGraphBuilder)) {
            Log("QI -> 1999 face\n");
            *ppv = (void *)this;
            m_vtbl = vtbl_proxy1999;
            AddRef();
            return S_OK;
        }
        if (GuidEqLoose(&riid, &IID_IGraphBuilder2)) {
            *ppv = (void *)this;
            m_vtbl = vtbl_proxy2002;
            AddRef();
            return S_OK;
        }
        if (GuidEqLoose(&riid, &IID_IFindPin)) {
            *ppv = (void *)this;
            m_vtbl = vtbl_findpin;
            AddRef();
            return S_OK;
        }
    }
    /* everything else: the quartz graph's own faces (1999 face only -
     * the 2002 face is SELF-CONTAINED and NEVER has a quartz graph:
     * a direct DGCO is impossible for the whole session in a 2002
     * client process, so asking for it would just fail (0x80004002)
     * after a slow fresh-thread retry. Answer E_NOINTERFACE. */
    Log("QI -> forward to quartz\n");
    {
        ProxyState *st = PS(this);
        if (st && st->pUnk)
            return st->pUnk->QueryInterface(riid, ppv);
    }
    if (era == ERA_2002)
        return E_NOINTERFACE;
    /* 1999 face: graph not created yet. Never create it while an
     * activation is in flight (nested activations are broken in this
     * runtime); a post-activation QI is top-level and may create it. */
    if (s_inActivation)
        return E_NOINTERFACE;
    {
        ProxyState *st = PS(this);
        if (!st)
            return E_NOINTERFACE;
        if (FAILED(EnsureQuartz("QI-forward")))
            return E_NOINTERFACE;
        return st->pUnk->QueryInterface(riid, ppv);
    }
}

/* Is this pin part of a recorded 2002-face connection? */
static int f26_conn_is(ProxyState *st, IPin *p)
{
    for (int i = 0; i < st->f26connn; i++)
        if (st->f26conn[i].po == p || st->f26conn[i].pi == p)
            return 1;
    return 0;
}

HRESULT CProxyGraph::FindUnconnected(PIN_DIRECTION dir, IPin **ppPin)
{
    ProxyState *st = PS(this);
    if (!st)
        return E_FAIL;
    if (ppPin)
        *ppPin = NULL;

    /* ---------------- 2002+ SELF-CONTAINED (players) ----------------
     * No quartz graph, ever: walk the client's OWN filter list
     * (2002-ABI IBaseFilter objects) and return the first unconnected
     * pin of the requested direction. 2002 IBaseFilter has no
     * EnumPins, so FindPin(dir, NULL) is used: it returns the first
     * pin of that direction (this camera has one pin per filter).
     * Connection state comes from the face's OWN ledger (every
     * ConnectDirect/Disconnect passes through it) - NOT from a
     * ConnectedTo call on the pin: 2002 IPin slot 4 is ConnectedTo,
     * but on a 1996-ABI pin slot 4 is ReceiveConnection (only slots
     * 3/5/8/17 agree between the eras).
     * Empty list = the 1996 layer's post-construction probe (it runs
     * before the client adds anything): answer with the synthetic
     * 1996-ABI dummy pin (S_OK). A FAILURE here makes the layer
     * RELEASE the wrapper without handing it to the client - the
     * client would be left with a dangling pointer (verified
     * 2026-11-24). */
    if (st->era == ERA_2002) {
        if (st->f26n == 0) {
            if (ppPin) {
                /* ppPin is a RAW client out-param - SEH-guard. */
                IPin *dummy = (IPin *)((dir == PINDIR_INPUT)
                                         ? &s_dummyPinIn : &s_dummyPinOut);
                FG26_GUARD_OUT(ppPin, dummy);
                p_AddRef(dummy);
            }
            Log("FindUnconnected 2002: empty list -> dummy pin dir=%d\n",
                (int)dir);
            return S_OK;
        }
        for (int i = 0; i < st->f26n; i++) {
            IPin *p = NULL;
            /* The ledger filter is a raw client object and ppPin a
             * client out-param - SEH-guard both. */
            HRESULT hfp = E_FAIL;
            FG26_SEH(hfp,
                (st->f26[i].f->FindPin(dir == PINDIR_INPUT, NULL, &p)),
                E_FAIL);
            if (hfp != S_OK)
                continue;
            if (f26_conn_is(st, p)) {
                p->Release();
                continue;
            }
            if (ppPin) {
                __try { *ppPin = p; }
                __except (EXCEPTION_EXECUTE_HANDLER) {
                    p->Release();
                    return E_POINTER;
                }
            } /* hand over FindPin's reference */
            Log("FindUnconnected 2002: dir=%d -> %p (filter %d)\n",
                (int)dir, (void *)p, i);
            return S_OK;
        }
        Log("FindUnconnected 2002: dir=%d -> all connected (n=%d)\n",
            (int)dir, st->f26n);
        return VFW_E_NOT_FOUND;
    }

    /* ---------------- 1999 (forward to quartz) ----------------------
     * No real graph yet: answer with the synthetic 1996-ABI dummy pin
     * (S_OK). A FAILURE here (E_FAIL / VFW_E_NOT_FOUND) makes the 1996
     * layer's post-construction probe RELEASE the wrapper instead of
     * handing it to the client - the client would be left with a
     * dangling pointer (verified 2026-11-24). The real quartz graph
     * cannot exist at probe time (the in-flight DGCO that would create
     * it fails), so the dummy is the only viable answer. Once the
     * client's first real method lazily creates the graph (top-level),
     * pUnk is set and real pins are returned from it below. */
    if (!st->pUnk) {
        if (ppPin) {
            *ppPin = (IPin *)((dir == PINDIR_INPUT) ? &s_dummyPinIn
                                                    : &s_dummyPinOut);
            p_AddRef(*ppPin);
        }
        /* DIAGNOSTIC: the 1996 layer absorbs the client's AddFilter
         * calls and books them in the 1996 CFilterGraph slots of THIS
         * object (+0xA8 head / +0xB0 tail / +0xB8 count; the
         * constructor sentinel-filled them with `this` = empty list).
         * Dump them to see what the layer recorded. If head != this,
         * hexdump the first 32 bytes of the head node to identify the
         * node layout (filter ptr / next ptr offsets). */
        {
            char *b = (char *)this;
            void *head = *(void **)(b + 0xA8);
            void *tail = *(void **)(b + 0xB0);
            long count = *(long *)(b + 0xB8);
            Log("FindUnconnected 1999: no graph yet -> dummy pin dir=%d "
                "list head=%p tail=%p count=%ld (self=%p)\n",
                (int)dir, head, tail, count, (void *)this);
            if (head && head != (void *)this) {
                unsigned char *n = (unsigned char *)head;
                Log("  node@%p: %02x%02x%02x%02x %02x%02x%02x%02x "
                    "%02x%02x%02x%02x %02x%02x%02x%02x\n",
                    (void *)head,
                    n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7],
                    n[8], n[9], n[10], n[11], n[12], n[13], n[14], n[15],
                    n[16], n[17], n[18], n[19], n[20], n[21], n[22], n[23]);
            }
        }
        return S_OK;
    }
    IGraphBuilder99 *g = GBx("FindUnconnected");
    if (!g)
        return E_FAIL;
    IEnumFilters *ef = NULL;
    HRESULT hr = g->EnumFilters(&ef);
    if (FAILED(hr))
        return hr;
    IBaseFilter *f = NULL;
    while (S_OK == ef->Next(1, (void **)&f, NULL)) {
        IEnumPins *ep = NULL;
        hr = f->EnumPins((void **)&ep);
        if (SUCCEEDED(hr)) {
            IPin *p = NULL;
            while (S_OK == ep->Next(1, (void **)&p, NULL)) {
                PIN_DIRECTION d = PINDIR_INPUT;
                IPin *other = NULL;
                int unconnected = 0;
                if (S_OK == p->QueryDirection(&d) && d == dir) {
                    if (p->ConnectedTo(&other) != S_OK)
                        unconnected = 1;
                }
                if (other)
                    other->Release();
                if (unconnected) {
                    *ppPin = p; /* hand over the enumerator's reference */
                    ep->Release();
                    f->Release();
                    ef->Release();
                    return S_OK;
                }
                p->Release();
            }
        }
        if (ep)
            ep->Release();
        f->Release();
    }
    ef->Release();
    return VFW_E_NOT_FOUND;
}

HRESULT CProxyGraph::FindPinByName(const wchar_t *name, PIN_DIRECTION dir,
                                   IPin **ppPin)
{
    if (!name)
        return E_INVALIDARG;
    ProxyState *st = PS(this);
    if (!st)
        return E_FAIL;
    if (ppPin) {
        /* ppPin is a RAW client out-param - SEH-guard the write. */
        __try { *ppPin = NULL; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return E_POINTER; }
    }

    /* 2002+ SELF-CONTAINED: walk the client's filter list (2002-ABI
     * IBaseFilter::GetPin + IPin::QueryPinInfo on the layer's pin
     * wrappers); match name AND direction. */
    if (st->era == ERA_2002) {
        for (int i = 0; i < st->f26n; i++) {
            for (int d = 0; d < 2; d++) {
                IPin *p = NULL;
                /* Ledger filter, client name and ppPin are raw
                 * pointers - SEH-guard every dereference. */
                HRESULT hgp = E_FAIL;
                FG26_SEH(hgp, (st->f26[i].f->GetPin(d, &p)), E_FAIL);
                if (hgp != S_OK)
                    continue;
                FGPIN_INFO info;
                info.pFilter = NULL; /* QueryPinInfo may leave it unset */
                int match = 0;
                HRESULT hqi = E_FAIL;
                FG26_SEH(hqi, (p->QueryPinInfo(&info)), E_FAIL);
                if (SUCCEEDED(hqi)) {
                    FG26_SEH(match,
                        (wcscmp(info.achName, name) == 0 &&
                         (PIN_DIRECTION)info.dir == dir), 0);
                }
                if (info.pFilter) {
                    ULONG rel = 0;
                    FG26_SEH(rel, (info.pFilter->Release()), 0);
                }
                if (match) {
                    if (ppPin) {
                        __try { *ppPin = p; }
                        __except (EXCEPTION_EXECUTE_HANDLER) {
                            p->Release();
                            return E_POINTER;
                        }
                    } /* hand over GetPin's reference */
                    __try {
                        Log("FindPinByName 2002: %ls dir=%d -> %p "
                            "(filter %d)\n",
                            name, (int)dir, (void *)p, i);
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                        Log("FindPinByName 2002: <unreadable name> "
                            "dir=%d -> %p (filter %d)\n",
                            (int)dir, (void *)p, i);
                    }
                    return S_OK;
                }
                p->Release();
            }
        }
        __try {
            Log("FindPinByName 2002: %ls -> none (n=%d)\n",
                name, st->f26n);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("FindPinByName 2002: <unreadable name> -> none (n=%d)\n",
                st->f26n);
        }
        return VFW_E_NOT_FOUND;
    }

    /* 1999: forward to the quartz graph */
    IGraphBuilder99 *g = GBx("FindPinByName");
    if (!g)
        return E_FAIL;
    IEnumFilters *ef = NULL;
    HRESULT hr = g->EnumFilters(&ef);
    if (FAILED(hr))
        return hr;
    IBaseFilter *f = NULL;
    while (S_OK == ef->Next(1, (void **)&f, NULL)) {
        IEnumPins *ep = NULL;
        hr = f->EnumPins((void **)&ep);
        if (SUCCEEDED(hr)) {
            IPin *p = NULL;
            while (S_OK == ep->Next(1, (void **)&p, NULL)) {
                FGPIN_INFO info;
                info.pFilter = NULL;
                int match = 0;
                if (S_OK == p->QueryPinInfo(&info) &&
                    info.dir == dir &&
                    wcscmp(info.achName, name) == 0)
                    match = 1;
                if (info.pFilter)
                    info.pFilter->Release();
                if (match) {
                    *ppPin = p;
                    ep->Release();
                    f->Release();
                    ef->Release();
                    return S_OK;
                }
                p->Release();
            }
        }
        if (ep)
            ep->Release();
        f->Release();
    }
    ef->Release();
    return VFW_E_NOT_FOUND;
}

/* ------------------------- class activation ------------------------- */

/* Create the real quartz graph by calling quartz.dll's
 * DllGetClassObject DIRECTLY (qprobe2-verified, 2026-11-23):
 *   LoadLibrary(quartz.dll) -> DllGetClassObject(E436EBB3,
 *   IID_IClassFactory) -> CreateInstance(NULL, IID_IUnknown)
 *   -> QI(IGraphBuilder).
 *
 * Why NOT CoCreateInstance (the old way):
 *   1. the 1996 combase activation path's post-construction phase
 *      crashes on the raw quartz object (quartz+0x18d88 read-from-
 *      NULL, verified 2026-11-23) - it is a lottery, not a protocol;
 *   2. E436EBB3 is now routed to THIS DLL in HKCU (the 2002+ face),
 *      so a registry activation would re-enter fgproxy forever.
 * A direct call is a plain function call: no registry, no combase
 * post-construction, no recursion. It must still not run while an
 * activation is in flight (nested work of any kind is broken in
 * this runtime), so it is only ever called from
 * CProxyGraph::EnsureQuartz(), i.e. at the wrapper's first method
 * call - AFTER the creating CoCreateInstance has returned.
 *
 * Factory constraints (verified): the quartz factory accepts ONLY
 * IID_IUnknown at activation time (IGraphBuilder is rejected with
 * E_NOINTERFACE); the object then accepts a QI for the documented
 * IGraphBuilder.
 *
 * Thread context matters (verified 2026-11-23, qprobe3/qprobe4):
 * the DGCO fails with E_FAIL when the calling thread is inside the
 * 1996 combase activation/probe machinery (that is what happens
 * when the layer's post-construction probe on a QI'd face calls a
 * wrapper method whose EnsureQuartz reaches here mid-probe). A
 * fresh thread with clean state succeeds. CreateQuartzGraph below
 * therefore retries on a worker thread when the in-place call
 * fails. */
typedef HRESULT (STDAPICALLTYPE *DGCO_fn)(const FGGUID *,
                                          const FGGUID *, void **);
/* minimal IClassFactory, to drive quartz's own factory */
struct IClassFactoryQ {
    virtual HRESULT QI(REFIID, void **) = 0;
    virtual ULONG AddRef(void) = 0;
    virtual ULONG Release(void) = 0;
    virtual HRESULT CreateInstance(void *, REFIID, void **) = 0;
    virtual HRESULT LockServer(int) = 0;
};

/* ------------------------- quartz priming --------------------------- */
/* The FIRST quartz DGCO in a process latches the 1996 combase's
 * process-wide riid state: primed while the state is CLEAN (before
 * the first combase activation) -> every later DGCO works, even
 * mid-activation / with a layer-owned wrapper alive (qprobe3
 * 2026-11-24: steps 0/2/4 prime, step 6 after a real combase
 * activation -> S_OK). First DGCO in a DIRTY state (outer
 * activation in flight, e.g. graph_test's IGraphBuilder riid) ->
 * E_NOINTERFACE on every riid variant, in-place AND on a fresh
 * thread, for the rest of the process (qprobe4b, graph_test runs
 * 2026-11-24). So we prime here, at fgproxy.dll load: the 1996
 * layer has not started the activation's riid bookkeeping yet.
 *
 * Loader-lock safety: DllMain runs under the loader lock. This does
 * NO LoadLibrary (only if quartz.dll is ALREADY loaded) and no
 * registry calls - just one DGCO + CreateInstance + Release cycle
 * into the already-resident quartz.dll, exactly the clean-state
 * sequence qprobe3 steps 0/2/4 proved. If quartz is not loaded
 * yet, skip: the lazy path will try later (best effort). */
static void PrimeQuartz(void)
{
    static int done = 0;
    if (done) {
        Mark("MARK:PQ already-done\n");
        return;
    }
    done = 1;
    Mark("MARK:PQ proceed\n");
    HMODULE hq = GetModuleHandleW(L"quartz.dll");
    if (!hq) {
        Mark("MARK:PQ quartz NOT loaded\n");
        Log("quartz prime: quartz.dll NOT loaded yet, skip\n");
        return;
    }
    Mark("MARK:PQ quartz loaded\n");
    DGCO_fn dg = (DGCO_fn)(DWORD_PTR)GetProcAddress(hq,
                                                     "DllGetClassObject");
    if (!dg) {
        Mark("MARK:PQ no dgco export\n");
        Log("quartz prime: no DllGetClassObject export, skip\n");
        return;
    }
    IClassFactoryQ *fac = NULL;
    Mark("MARK:PQ calling quartz dg\n");
    HRESULT hr = dg(&CLSID_FGLegacy, &IID_IUnknown, (void **)&fac);
    MarkNum("MARK:PQ dg returned hr=", (long)hr);
    if (FAILED(hr) || !fac) {
        Mark("MARK:PQ dg/fac FAIL\n");
        Log("quartz prime: DGCO failed hr=0x%08X (dirty state?)\n",
            (unsigned)hr);
        return; /* dirty state already: priming impossible, note it */
    }
    IUnknown *pu = NULL;
    Mark("MARK:PQ calling CreateInstance\n");
    hr = fac->CreateInstance(NULL, IID_IUnknown, (void **)&pu);
    MarkNum("MARK:PQ CreateInstance hr=", (long)hr);
    if (SUCCEEDED(hr) && pu) {
        Mark("MARK:PQ releasing pu\n");
        pu->Release();
    }
    Mark("MARK:PQ releasing fac\n");
    fac->Release();
    Mark("MARK:PQ pre-PRIMED-log\n");
    Log("quartz PRIMED at DllMain (clean state) hr=0x%08X\n",
        (unsigned)hr);
    Mark("MARK:PQ end\n");
}

static HRESULT CreateQuartzGraphDirect(IGraphBuilder99 **ppgb)
{
    Mark("MARK:CQGD enter\n");
    HMODULE h = LoadLibraryExW(L"C:\\Windows\\System32\\quartz.dll",
                               NULL, 0);
    if (!h)
        return E_FAIL;
    DGCO_fn dg = (DGCO_fn)(DWORD_PTR)GetProcAddress(h,
                                                     "DllGetClassObject");
    if (!dg)
        return E_FAIL;
    IClassFactoryQ *fac = NULL;
    /* The 1996 COM increments riid Data1 while an activation is in
     * flight, so the documented IID_IClassFactory (Data1=1) reaches
     * quartz as Data1=2 and is rejected with E_NOINTERFACE. Quartz
     * accepts both IID_IUnknown (Data1=0) and IID_IClassFactory
     * (Data1=1); Data1=0 survives a +1 shift (becomes 1). Try the
     * shift-surviving variant first, then the documented one. */
    static const FGGUID dgcoRiids[] = {
        IID_IUnknown,            /* Data1=0: clean->0, shifted->1  */
        IID_IClassFactory,       /* Data1=1: documented            */
        IID_IUnknownUnshifted,   /* Data1=-1: shifted->0           */
    };
    HRESULT hr = E_FAIL;
    int i;
    for (i = 0; i < 3; i++) {
        fac = NULL;
        hr = dg(&CLSID_FGLegacy, &dgcoRiids[i], (void **)&fac);
        Log("quartz DGCO direct riid[%d] d1=%08X hr=0x%08X fac=%p\n",
            i, (unsigned)dgcoRiids[i].Data1, (unsigned)hr, (void *)fac);
        if (SUCCEEDED(hr) && fac)
            break;
    }
    if (FAILED(hr) || !fac)
        return FAILED(hr) ? hr : E_FAIL;
    IUnknown *pu = NULL;
    /* Same Data1-shift exposure as the DGCO: try the shift-surviving
     * IUnknown variants for the factory CreateInstance. */
    static const FGGUID ciRiids[] = {
        IID_IUnknown,          /* Data1=0: clean->0, shifted->1    */
        IID_IClassFactory,     /* Data1=1                          */
        IID_IUnknownUnshifted, /* Data1=-1: shifted->0             */
    };
    for (i = 0; i < 3; i++) {
        pu = NULL;
        hr = fac->CreateInstance(NULL, ciRiids[i], (void **)&pu);
        Log("quartz DGCO CreateInstance riid[%d] d1=%08X hr=0x%08X pu=%p\n",
            i, (unsigned)ciRiids[i].Data1, (unsigned)hr, (void *)pu);
        if (SUCCEEDED(hr) && pu)
            break;
    }
    if (FAILED(hr) || !pu) {
        fac->Release();
        return FAILED(hr) ? hr : E_FAIL;
    }
    /* Quartz may expose IGraphBuilder under the documented IID or the
     * Data1+1 shifted variant (see IID_IGraphBuilderShifted). */
    static const FGGUID gbRiids[] = {
        IID_IGraphBuilder,
        IID_IGraphBuilderShifted,
    };
    for (i = 0; i < 2; i++) {
        *ppgb = NULL;
        hr = pu->QueryInterface(gbRiids[i], (void **)ppgb);
        Log("QI IGraphBuilder riid[%d] d1=%08X hr=0x%08X\n",
            i, (unsigned)gbRiids[i].Data1, (unsigned)hr);
        if (SUCCEEDED(hr) && *ppgb)
            break;
    }
    if (FAILED(hr) || !*ppgb) {
        pu->Release();
        fac->Release();
        return FAILED(hr) ? hr : E_FAIL;
    }
    pu->Release();
    fac->Release();
    return S_OK;
}
/* The reduced SDK has no thread/heap/event declarations; minimal
 * hand-written prototypes (standard Win32 signatures). */
extern "C" {
void *CreateThread(const void *sa, unsigned long sz,
                   unsigned long (__stdcall *fn)(void *), void *arg,
                   unsigned long fl, unsigned long *tid);
unsigned long WaitForSingleObject(void *h, unsigned long ms);
int CloseHandle(void *h);
void *CreateEventW(const void *sa, int manualReset, int initialSet,
                   const void *name);
int SetEvent(void *h);
void *GetProcessHeap(void);
void *HeapAlloc(void *h, unsigned long fl, unsigned long sz);
int HeapFree(void *h, unsigned long fl, void *p);
}
#ifndef WAIT_OBJECT_0
#define WAIT_OBJECT_0 0L
#endif
#ifndef INFINITE
#define INFINITE 0xFFFFFFFFL
#endif

struct DGCOWork
{
    IGraphBuilder99 **ppgb;
    HRESULT hr;
    void *ev;
};
static unsigned long __stdcall dgcoThread(void *pv)
{
    DGCOWork *w = (DGCOWork *)pv;
    w->hr = CreateQuartzGraphDirect(w->ppgb);
    SetEvent(w->ev);
    return 0;
}
static HRESULT CreateQuartzGraph(IGraphBuilder99 **ppgb)
{
    HRESULT hr = CreateQuartzGraphDirect(ppgb);
    if (SUCCEEDED(hr))
        return S_OK;
    /* In-place DGCO failed: the calling thread is inside the 1996
     * combase activation machinery (verified 2026-11-23: any DGCO
     * while an activation is in progress fails with E_FAIL; the same
     * DGCO from a clean thread succeeds - qprobe3/qprobe4). Retry
     * from a fresh worker thread with clean state. The worker makes
     * NO combase calls (plain DGCO + QI on the raw object). */
    Log("quartz DGCO failed (0x%08X) in-place; retry on fresh thread\n",
        (unsigned)hr);
    void *ph = GetProcessHeap();
    DGCOWork *w = (DGCOWork *)HeapAlloc(ph, 0, sizeof(DGCOWork));
    if (!w)
        return hr;
    w->ppgb = ppgb;
    w->hr = E_FAIL;
    w->ev = CreateEventW(NULL, 1, 0, NULL);
    if (!w->ev) {
        HeapFree(ph, 0, w);
        return hr;
    }
    void *th = CreateThread(NULL, 0, dgcoThread, w, 0, NULL);
    if (!th) {
        CloseHandle(w->ev);
        HeapFree(ph, 0, w);
        return hr;
    }
    WaitForSingleObject(w->ev, 10000);
    CloseHandle(th);
    CloseHandle(w->ev);
    hr = w->hr;
    /* w is intentionally NOT freed: after a 10 s timeout the worker
     * may still be running (it writes w->hr before SetEvent); leaking
     * this 24-byte struct on the rare timeout path is safer than a
     * use-after-free. */
    Log("quartz DGCO thread-retry hr=0x%08X\n", (unsigned)hr);
    return hr;
}

extern "C" HRESULT STDAPICALLTYPE
DllGetClassObject(REFCLSID rcls, REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    Mark("MARK:DGCO enter\n");
    init_proxy1999_face();
    memcpy(s_defaultFace, vtbl_proxy1999, sizeof(s_defaultFace));
    init_proxy2002_gb();
    init_proxy2002_findpin();
    init_proxy2002_igb2();
    init_proxy2002_mf();
    init_proxy2002_mc();
    init_proxy2002_findpin_face();
    init_proxy2002_igb2_face();
    init_proxy2002_mf_face();
    init_proxy2002_mc_face();
    init_factory_face();
    memcpy(s_factoryFace, vtbl_factory, sizeof(s_factoryFace));
    Log("DllGetClassObject enter\n");
    LogGuid("rcls ", &rcls);
    LogGuid("riid ", &riid);
    /* Dual registration (HKCU): each CLSID selects the face era.
     * 56A86893 (documented CLSID_FilterGraph) -> 1999 face, for
     * 1999-ABI clients. E436EBB3 (the players' CLSID) -> 2002+
     * face, for 2002+-ABI clients (VLC, MPC-BE). The recursion
     * concern that used to forbid handling E436EBB3 here is gone:
     * the quartz graph is now created by a DIRECT DllGetClassObject
     * into quartz.dll, which never touches the registry (see
     * CreateQuartzGraph). */
    int era = 0;
    if (GuidEq(&rcls, &CLSID_FGModern))
        era = ERA_1999;
    else if (GuidEq(&rcls, &CLSID_FGLegacy))
        era = ERA_2002;
    MarkNum("MARK:DGCO era=", (long)era);
    if (!era) {
        Mark("MARK:DGCO era0 REJECT\n");
        return CLASS_E_CLASSNOTAVAILABLE;
    }

    /* re-entrant call (pre-warm activating our own CLSID): bail out
     * cleanly; the outer activation does the real work */
    if (s_inActivation) {
        Mark("MARK:DGCO REENTRANT bail\n");
        Log("DllGetClassObject REENTRANT - bail\n");
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    s_inActivation = 1;
    Mark("MARK:DGCO factory path\n");

    /* Return a proper IClassFactory (the 1996 COM ALWAYS asks for
     * IID_IClassFactory here, then calls CreateInstance on the
     * result - the standard inproc protocol). The factory's
     * CreateInstance creates the wrapper (WITHOUT a quartz graph -
     * lazy init, since a nested activation is broken in this
     * runtime) and QIs it for the requested riid, setting *ppv.
     * Returning the object directly made COM's CreateInstance land
     * on the object's slot 3 (AddFilter), which never set *ppv ->
     * the read-from-NULL crash in combase.dll+0x10033e. */
    CProxyFactory *fac = new CProxyFactory(era);
    Log("factory created p=%p era=%d\n", (void *)fac, era);
    HRESULT hr = fac->QI(riid, ppv);
    Log("factory QI hr=0x%08X out=%p\n", (unsigned)hr,
        ppv ? *ppv : (void *)NULL);
    /* Release the factory's own "self" reference:
     *   - QI succeeded: refcount 2 -> 1, COM keeps the factory;
     *   - QI failed:    refcount 1 -> 0, destructor runs. */
    fac->Release();
    s_inActivation = 0;
    Log("DllGetClassObject returning hr=0x%08X\n", (unsigned)hr);
    return hr;
}

extern "C" HRESULT STDAPICALLTYPE DllCanUnloadNow(void)
{
    /* wrappers are alive as long as their quartz graph is; keep loaded */
    return S_FALSE;
}

extern "C" HRESULT STDAPICALLTYPE DllRegisterServer(void)
{
    return S_OK;
}

extern "C" HRESULT STDAPICALLTYPE DllUnregisterServer(void)
{
    return S_OK;
}
