/**
 * smoke_policy.cpp - Negotiation-policy v3 regression test for yc76filter.dll
 *
 * Verifies the negotiation policy at the COM level (no camera, no OBS,
 * no graph): policy v3 = "any TABLE resolution is switchable through
 * SetFormat (dynamic, webcam-driver style; supersedes v2's resolution
 * contract), the FORMAT is negotiable within it, and the enumeration
 * parks the configured resolution at index 0 AND last so sweep-style
 * callers (2026 quartz / VLC) land on the fast default".
 *
 *   basics   DLL exports, DllGetClassObject, CreateInstance, IBaseFilter,
 *            EnumPins, output pin QI to the stream-config face.
 *   P1       GetFormat reports the configured type (whatever the registry /
 *            compiled default says) - recorded as the reference.
 *   P2       SetFormat(same resolution, OTHER format) -> S_OK AND applied:
 *            GetFormat now reports the other format at the same resolution.
 *            This is the OBS/libdshowcapture path: it QIs the pin with
 *            C6E13340 (the 2026-era IAMStreamConfig GUID - proven by the
 *            live OBS trace pid 40616: "pin QI riid 40 33 e1 c6 ..." and
 *            "streamconfig SetFormat 160x136 fps=11 fmt=1"), scores planar
 *            formats above packed ones (GetFormatRating), commits 160x136
 *            YV12 through SetFormat, trusts the S_OK and locks its
 *            CapturePin to expectedSubType=YV12. Policy v1 answered
 *            S_OK-but-IGNORED -> ConnectDirect died with
 *            VFW_E_NO_ACCEPTABLE_TYPES (black video in OBS, 2026-12-10).
 *   P3       SetFormat(DIFFERENT TABLE resolution) -> S_OK AND APPLIED
 *            (policy v3 dynamic switch; the stream is not running in
 *            this test, so the hardware mode - written only at stream
 *            start - picks up the new shape). P3b: SetFormat(UNKNOWN
 *            resolution) stays S_OK + IGNORED (sweep-safe), GetFormat
 *            unchanged.
 *   P4       SetFormat(reference resolution, reference format) -> applied:
 *            the pin switches back (idempotence).
 *   P5       GetNumberOfCapabilities -> 6 entries of sizeof(VIDEO_
 *            STREAM_CONFIG_CAPS) - the FULL table again (policy v3:
 *            resolution changes are applied, so every dropdown entry
 *            is deliverable -> no S_OK-but-IGNORED trap left). Order:
 *            index 0 = configured reference, LAST index = configured
 *            resolution / other format (the quartz sweep keeps the
 *            last commit), middle slots = the other resolutions;
 *            every entry carries a table resolution; GetStreamCaps(6)
 *            -> E_INVALIDARG.
 *
 * Header/GUID notes (reduced 26100 SDK on this machine):
 *   - There is NO strmiids.h; the project's dshow\ds99.h replaces the
 *     1995-era strmif.h with the 1999 vtable layouts the runtime uses.
 *     This test includes the SAME ds99.h, so every vtable slot matches
 *     the filter's faces by construction.
 *   - The reduced strmiids.lib does NOT contain the classic 9b7472c1
 *     IAMStreamConfig GUID; the DLL's IID_IAMStreamConfig resolves to
 *     C6E13340-30AC-11d0-A18C-00A0C9118956 (byte-search proof + live
 *     trace). All GUIDs below are therefore defined locally with the
 *     values the filter actually compares against - no strmiids.lib
 *     link dependency.
 *   - VIDEOINFOHEADER is copied verbatim from um\amvideo.h (bmiHeader
 *     LAST); ds99.h does not define it.
 *
 * Usage: smoke_policy.exe [path-to-yc76filter.dll]
 * Exit code 0 = PASS, 1 = FAIL
 */

#include <windows.h>
#include <objbase.h>      /* IPersist, IClassFactory - must precede ds99.h */
#include <stdio.h>
#include "ds99.h"         /* project's 1999-ABI header (via /I..\dshow) */

/* --------------------------------------------------------------------------
 * Locally defined GUIDs (values proven against the filter's QI comparisons
 * and the live traces; unique k-names avoid any header collision)
 * ------------------------------------------------------------------------ */

/* CLSID {E35D8B60-1B4C-4E8A-9B2F-7C3A1D5E6F8A} - dshow/Yc76Guids.h */
static const CLSID kCLSID_Yc76Filter = {
    0xe35d8b60, 0x1b4c, 0x4e8a, { 0x9b, 0x2f, 0x7c, 0x3a, 0x1d, 0x5e, 0x6f, 0x8a }
};

static const GUID kIID_IClassFactory = {
    0x00000001, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 }
};

static const GUID kIID_IBaseFilter = {
    0x56a86895, 0x0ad4, 0x11ce, { 0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 }
};

/* The stream-config face the 2026 callers (OBS/libdshowcapture, quartz)
   QI the pin with - ds99.h MIDL_INTERFACE("C6E13340-...") + the DLL's
   IID_IAMStreamConfig from the reduced strmiids.lib. */
static const GUID kIID_IAMStreamConfig2026 = {
    0xc6e13340, 0x30ac, 0x11d0, { 0xa1, 0x8c, 0x00, 0xa0, 0xc9, 0x11, 0x89, 0x56 }
};

static const GUID kMT_Video      = { 0x73646976, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID kMT_YUY2       = { 0x32595559, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID kMT_YV12       = { 0x32315659, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID kFmt_VideoInfo = { 0x05589f80, 0xc356, 0x11ce, { 0xbf,0x01,0x00,0xaa,0x00,0x55,0x59,0x5a } };

#ifndef MAKEFOURCC
#define MAKEFOURCC(a,b,c,d) \
    ((DWORD)(a) | ((DWORD)(b) << 8) | ((DWORD)(c) << 16) | ((DWORD)(d) << 24))
#endif

/* Verbatim copy of um\amvideo.h tagVIDEOINFOHEADER (bmiHeader LAST). */
typedef struct tagVIDEOINFOHEADER {
    RECT            rcSource;
    RECT            rcTarget;
    DWORD           dwBitRate;
    DWORD           dwBitErrorRate;
    REFERENCE_TIME  AvgTimePerFrame;
    BITMAPINFOHEADER bmiHeader;
} VIDEOINFOHEADER;

typedef HRESULT (STDAPICALLTYPE *PFN_DLLGetClassObject)(REFCLSID, REFIID, LPVOID *);

static ULONG g_failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { \
        printf("  [PASS] %s\n", msg); \
    } else { \
        printf("  [FAIL] %s\n", msg); \
        g_failures++; \
    } \
} while (0);

/* Candidate resolutions of the filter's table (dshow/Yc76Filter.h) - only
   used to find a resolution DIFFERENT from the configured one for P3. */
static const int CAND_W[] = { 160, 176, 320 };
static const int CAND_H[] = { 136, 144, 240 };
static const int CAND_N = 3;

/* Build a video AM_MEDIA_TYPE the way libdshowcapture/quartz would offer
   it. Allocation matches the filter's CreateMediaType (CoTaskMemAlloc for
   both struct and format block) so FreeSmokeType can release it. */
static HRESULT MakeVideoType(AM_MEDIA_TYPE *pmt, int w, int h, bool yv12)
{
    ZeroMemory(pmt, sizeof(*pmt));
    pmt->majortype = kMT_Video;
    pmt->subtype = yv12 ? kMT_YV12 : kMT_YUY2;
    pmt->bTemporalCompression = TRUE;
    pmt->formattype = kFmt_VideoInfo;
    pmt->cbFormat = sizeof(VIDEOINFOHEADER);
    pmt->pbFormat = (BYTE *)CoTaskMemAlloc(sizeof(VIDEOINFOHEADER));
    if (!pmt->pbFormat) return E_OUTOFMEMORY;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    ZeroMemory(pvi, sizeof(*pvi));
    pvi->rcSource.left = 0;
    pvi->rcSource.top = 0;
    pvi->rcSource.right = w;
    pvi->rcSource.bottom = h;
    pvi->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    pvi->bmiHeader.biWidth = w;
    pvi->bmiHeader.biHeight = h;
    pvi->bmiHeader.biPlanes = 1;
    pvi->bmiHeader.biBitCount = yv12 ? 12 : 16;
    pvi->bmiHeader.biCompression = yv12
        ? MAKEFOURCC('I', '4', '2', '0')
        : MAKEFOURCC('Y', 'U', 'Y', '2');
    pvi->bmiHeader.biSizeImage = yv12 ? (DWORD)(w * h * 3 / 2) : (DWORD)(w * h * 2);
    pvi->AvgTimePerFrame = 10000000 / 11;   /* 11 fps - advisory anyway */
    return S_OK;
}

/* True when pmt describes exactly (w, h) in the requested format. */
static bool CheckType(const AM_MEDIA_TYPE *pmt, int w, int h, bool yv12)
{
    if (!pmt || !IsEqualGUID(pmt->majortype, kMT_Video)) return false;
    if (!IsEqualGUID(pmt->subtype, yv12 ? kMT_YV12 : kMT_YUY2)) return false;
    if (!IsEqualGUID(pmt->formattype, kFmt_VideoInfo) || !pmt->pbFormat) return false;
    const VIDEOINFOHEADER *pvi = (const VIDEOINFOHEADER *)pmt->pbFormat;
    return pvi->bmiHeader.biWidth == w && abs(pvi->bmiHeader.biHeight) == h;
}

/* True when two types describe the same video geometry/format. Used by P3
   so the "resolution change ignored" check is state-independent: it must
   hold no matter what format earlier SetFormat calls left the pin in
   (applied on v2, ignored on v1). */
static bool SameType(const AM_MEDIA_TYPE *a, const AM_MEDIA_TYPE *b)
{
    if (!a || !b) return false;
    if (!IsEqualGUID(a->majortype, b->majortype)) return false;
    if (!IsEqualGUID(a->subtype, b->subtype)) return false;
    if (!IsEqualGUID(a->formattype, b->formattype)) return false;
    if (!a->pbFormat || !b->pbFormat) return false;
    const VIDEOINFOHEADER *pa = (const VIDEOINFOHEADER *)a->pbFormat;
    const VIDEOINFOHEADER *pb = (const VIDEOINFOHEADER *)b->pbFormat;
    return pa->bmiHeader.biWidth == pb->bmiHeader.biWidth &&
           abs(pa->bmiHeader.biHeight) == abs(pb->bmiHeader.biHeight);
}

/* Release a type returned by the filter (CreateMediaType: CoTaskMemAlloc
   for struct AND format block). */
static void FreeSmokeType(AM_MEDIA_TYPE *pmt)
{
    if (!pmt) return;
    if (pmt->pbFormat) CoTaskMemFree(pmt->pbFormat);
    CoTaskMemFree(pmt);
}

int wmain(int argc, wchar_t **argv)
{
    const wchar_t *dllPath = (argc >= 2) ? argv[1]
        : L"..\\dshow\\build\\Release\\yc76filter.dll";

    setvbuf(stdout, NULL, _IONBF, 0);   /* progress survives a crash */
    printf("Loading DLL: %ls\n", dllPath);

    HMODULE hDll = LoadLibraryExW(dllPath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    CHECK(hDll != NULL, "LoadLibrary succeeds");
    if (!hDll) {
        printf("  (error %lu)\n", GetLastError());
        return 1;
    }

    PFN_DLLGetClassObject pDllGetClassObject =
        (PFN_DLLGetClassObject)GetProcAddress(hDll, "DllGetClassObject");
    CHECK(pDllGetClassObject != NULL, "DllGetClassObject exported");
    if (!pDllGetClassObject) {
        FreeLibrary(hDll);
        return 1;
    }

    IClassFactory *pFactory = NULL;
    HRESULT hr = pDllGetClassObject(kCLSID_Yc76Filter, kIID_IClassFactory,
                                    (LPVOID *)&pFactory);
    CHECK(SUCCEEDED(hr) && pFactory, "DllGetClassObject returns S_OK + IClassFactory");

    IBaseFilter *pFilter = NULL;
    if (SUCCEEDED(hr) && pFactory) {
        hr = pFactory->CreateInstance(NULL, kIID_IBaseFilter, (LPVOID *)&pFilter);
        CHECK(SUCCEEDED(hr) && pFilter, "CreateInstance(IID_IBaseFilter) succeeds");
        pFactory->Release();
    }

    IEnumPins *pEnum = NULL;
    IPin *pPin = NULL;
    if (pFilter) {
        hr = pFilter->EnumPins(&pEnum);
        CHECK(SUCCEEDED(hr) && pEnum, "IBaseFilter::EnumPins");
        if (SUCCEEDED(hr) && pEnum) {
            ULONG fetched = 0;
            hr = pEnum->Next(1, &pPin, &fetched);
            CHECK(SUCCEEDED(hr) && pPin && fetched == 1, "output pin enumerated");
            pEnum->Release();
        }
    }

    /* The stream-config face: QI with the GUID the 2026 callers use
       (C6E13340). ds99.h's IAMStreamConfig layout (SetFormat / GetFormat /
       GetNumberOfCapabilities / GetStreamCaps) is what the filter's face
       answers - same header on both sides. */
    IAMStreamConfig *pSC = NULL;
    if (pPin) {
        hr = pPin->QueryInterface(kIID_IAMStreamConfig2026, (LPVOID *)&pSC);
        CHECK(SUCCEEDED(hr) && pSC, "pin QI to stream-config face (C6E13340)");
    }

    if (pSC) {
        /* P1: reference = whatever the filter is configured with */
        AM_MEDIA_TYPE *ref = NULL;
        hr = pSC->GetFormat(&ref);
        CHECK(SUCCEEDED(hr) && ref, "P1 GetFormat (configured reference)");
        int refW = 0, refH = 0;
        bool refYv12 = false;
        if (SUCCEEDED(hr) && ref) {
            if (ref->pbFormat) {
                const VIDEOINFOHEADER *pvi = (const VIDEOINFOHEADER *)ref->pbFormat;
                refW = pvi->bmiHeader.biWidth;
                refH = abs(pvi->bmiHeader.biHeight);
            }
            refYv12 = IsEqualGUID(ref->subtype, kMT_YV12);
            FreeSmokeType(ref);
        }
        CHECK(refW > 0 && refH > 0, "P1 reference type carries dimensions");
        printf("       reference: %dx%d %s\n", refW, refH,
               refYv12 ? "YV12" : "YUY2");

        /* P2: format change at the configured resolution MUST apply */
        if (refW > 0 && refH > 0) {
            AM_MEDIA_TYPE other = { 0 };
            if (SUCCEEDED(MakeVideoType(&other, refW, refH, !refYv12))) {
                hr = pSC->SetFormat(&other);
                CHECK(hr == S_OK, "P2 SetFormat(other format, same res) -> S_OK");
                AM_MEDIA_TYPE *got = NULL;
                hr = pSC->GetFormat(&got);
                CHECK(SUCCEEDED(hr) && got && CheckType(got, refW, refH, !refYv12),
                      "P2 format change APPLIED (policy v2 - OBS path)");
                FreeSmokeType(got);
                CoTaskMemFree(other.pbFormat);   /* 'other' itself is on the stack */
            }

            /* P3: policy v3 - a resolution change at a TABLE
               resolution is APPLIED (dynamic switch, webcam-driver
               style). The stream is not running in this test, so the
               hardware mode - written only at stream start from the
               current software state - picks up the new shape. */
            int altW = 0, altH = 0;
            for (int i = 0; i < CAND_N; i++) {
                if (CAND_W[i] != refW || CAND_H[i] != refH) {
                    altW = CAND_W[i]; altH = CAND_H[i]; break;
                }
            }
            AM_MEDIA_TYPE alt = { 0 };
            if (altW && SUCCEEDED(MakeVideoType(&alt, altW, altH, refYv12))) {
                hr = pSC->SetFormat(&alt);
                CHECK(hr == S_OK, "P3 SetFormat(other table resolution) -> S_OK");
                AM_MEDIA_TYPE *got = NULL;
                hr = pSC->GetFormat(&got);
                CHECK(SUCCEEDED(hr) && got && CheckType(got, altW, altH, refYv12),
                      "P3 resolution change APPLIED (policy v3 - dynamic switch)");
                FreeSmokeType(got);
                CoTaskMemFree(alt.pbFormat);     /* 'alt' itself is on the stack */

                /* P3b: an UNKNOWN resolution (not in the table) stays
                   sweep-safe: S_OK but IGNORED, state unchanged. */
                AM_MEDIA_TYPE *preUnk = NULL;
                hr = pSC->GetFormat(&preUnk);
                CHECK(SUCCEEDED(hr) && preUnk, "P3b pre-state readable");
                AM_MEDIA_TYPE unk = { 0 };
                if (SUCCEEDED(MakeVideoType(&unk, 640, 480, refYv12))) {
                    hr = pSC->SetFormat(&unk);
                    CHECK(hr == S_OK, "P3b SetFormat(unknown 640x480) -> S_OK (sweep-safe)");
                    AM_MEDIA_TYPE *got2 = NULL;
                    hr = pSC->GetFormat(&got2);
                    CHECK(SUCCEEDED(hr) && got2 && SameType(preUnk, got2),
                          "P3b unknown resolution IGNORED (state unchanged)");
                    FreeSmokeType(got2);
                    CoTaskMemFree(unk.pbFormat);
                }
                FreeSmokeType(preUnk);
            }

            /* P4: switch back to the reference format */
            AM_MEDIA_TYPE back = { 0 };
            if (SUCCEEDED(MakeVideoType(&back, refW, refH, refYv12))) {
                hr = pSC->SetFormat(&back);
                CHECK(hr == S_OK, "P4 SetFormat(reference) -> S_OK");
                AM_MEDIA_TYPE *got = NULL;
                hr = pSC->GetFormat(&got);
                CHECK(SUCCEEDED(hr) && got && CheckType(got, refW, refH, refYv12),
                      "P4 reference resolution+format restored");
                FreeSmokeType(got);
                CoTaskMemFree(back.pbFormat);    /* 'back' itself is on the stack */
            }

            /* P5: enumeration - policy v3: the FULL table (3 res x 2
               formats = 6 entries) is listed again; resolution
               changes are APPLIED now, so every dropdown entry is
               deliverable (the S_OK-but-IGNORED trap is gone). Order:
               index 0 = configured reference (MPC-BE takes index 0),
               LAST index = configured resolution / other format (the
               2026 quartz sweep keeps the LAST commit -> VLC stays on
               the fast default), middle slots = the other
               resolutions. Index count -> E_INVALIDARG. */
            int count = 0, size = 0;
            hr = pSC->GetNumberOfCapabilities(&count, &size);
            CHECK(SUCCEEDED(hr) && count == CAND_N * 2 &&
                  size == (int)sizeof(VIDEO_STREAM_CONFIG_CAPS),
                  "P5 GetNumberOfCapabilities -> 6 x VIDEO_STREAM_CONFIG_CAPS (full table)");
            if (SUCCEEDED(hr) && count > 0 && size >= (int)sizeof(VIDEO_STREAM_CONFIG_CAPS)) {
                BYTE scc[sizeof(VIDEO_STREAM_CONFIG_CAPS)];
                AM_MEDIA_TYPE *cap0 = NULL;
                hr = pSC->GetStreamCaps(0, &cap0, scc);
                CHECK(SUCCEEDED(hr) && cap0 && CheckType(cap0, refW, refH, refYv12),
                      "P5 GetStreamCaps(0) == configured reference (index 0 = configured)");
                FreeSmokeType(cap0);

                AM_MEDIA_TYPE *capLast = NULL;
                hr = pSC->GetStreamCaps(count - 1, &capLast, scc);
                CHECK(SUCCEEDED(hr) && capLast && CheckType(capLast, refW, refH, !refYv12),
                      "P5 last index == configured resolution / other format (sweep lands on default)");
                FreeSmokeType(capLast);

                /* Every entry must carry a table resolution. */
                bool allKnown = true;
                for (int i = 0; i < count; i++) {
                    AM_MEDIA_TYPE *cap = NULL;
                    hr = pSC->GetStreamCaps(i, &cap, scc);
                    bool known = SUCCEEDED(hr) && cap && cap->pbFormat;
                    if (known) {
                        const VIDEOINFOHEADER *pvi = (const VIDEOINFOHEADER *)cap->pbFormat;
                        int w = pvi->bmiHeader.biWidth;
                        int h = abs(pvi->bmiHeader.biHeight);
                        known = false;
                        for (int c = 0; c < CAND_N; c++)
                            if (CAND_W[c] == w && CAND_H[c] == h) { known = true; break; }
                    }
                    if (!known) allKnown = false;
                    if (cap) FreeSmokeType(cap);
                }
                CHECK(allKnown, "P5 every enumerated entry carries a table resolution");

                AM_MEDIA_TYPE *capX = NULL;
                hr = pSC->GetStreamCaps(count, &capX, scc);
                CHECK(hr == E_INVALIDARG,
                      "P5 GetStreamCaps(count) -> E_INVALIDARG");
                if (capX) FreeSmokeType(capX);
            }
        }

        pSC->Release();
    }

    if (pPin) pPin->Release();
    if (pFilter) pFilter->Release();

    FreeLibrary(hDll);

    printf("\n%s: %lu check(s) failed\n",
           g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
