/**
 * Yc76Filter.h - DirectShow Source Filter for Intel YC76 camera
 *
 * Exposes the YC76 camera as a DirectShow capture device.
 * Compatible with Windows Camera app, Teams, Zoom, etc.
 *
 * USB streaming is driven through the base class worker thread:
 *   OnThreadCreate()  - find/initialize device, start isoc stream, register frame callback
 *   OnThreadDestroy() - stop isoc stream, close device
 * The libusb worker thread invokes the frame callback; the callback converts
 * the frame and stores it; the base class worker thread copies it into a
 * media sample in FillBuffer().
 */

#ifndef YC76FILTER_H
#define YC76FILTER_H

#include <windows.h>
#include <streams.h>
#include <ds99.h>
#include <dvdmedia.h>

#include "wxdebug.h"    // NAME macro
#include "wxutil.h"     // CCritSec, CAutoLock, CAMThread
#include "combase.h"    // CUnknown, CBaseObject, DECLARE_IUNKNOWN, GetInterface
#include "mtype.h"      // CMediaType
#include "amfilter.h"   // CBaseMediaFilter, CBaseFilter, CBaseOutputPin
#include "source.h"     // CSource, CSourceStream
#include <vfw.h>        // CAPSTATUS, FOURCC/MAKEFOURCC (26100 vfw.h is
                        // trimmed: CAPFORMAT/CAPSIZE/VIDEOCAPS are gone,
                        // so the classic versions are defined below)

#include "Yc76Guids.h"
#include "yc76.h"

/* ------------------------------------------------------------------------
 * Classic VFW capture structures (stable layout since 1993).
 *
 * Deliberately fixed-ANSI (char) sized: classic third-party players are
 * ANSI builds and pass buffers sized for the ANSI layout; writing into
 * a UNICODE player's (larger) buffer is overflow-safe, the reverse
 * would not be.
 * ------------------------------------------------------------------------ */
typedef struct {
    char szDriver[32];
    char szDesc[512];
    char szQual[32];
    char szCursor[32];
    char szReserved1[64];
    WORD wDriverVersion[4];
    char szord[4];
    WORD wMaxVideoWidth;
    WORD wMaxVideoHeight;
    WORD wMinVideoWidth;
    WORD wMinVideoHeight;
    DWORD dwMaxScale;
    DWORD dwFrameRateResolution;
    WORD  vPortCount;   /* WORD per vfw.h. This struct mirrors the
                            modern 704-byte VIDEOCAPSA layout
                            field-for-field, so sizeof(*pCap) equals
                            the player's 704-byte buffer exactly. */
} YC76_VIDEOCAPS;

typedef struct {
    WORD wMaxVideoWidth;
    WORD wMaxVideoHeight;
} YC76_CAPSIZE;

typedef struct {
    FOURCC fccType;
    WORD wResWidth;
    WORD wResHeight;
    WORD wMinWidth;
    WORD wMaxWidth;
    WORD wMinHeight;
    WORD wMaxHeight;
    long dwMinFPSGeneration;
    long dwMaxFPSGeneration;
    long wAvgTimePerFrame;
    long dwMaxDataRate;
} YC76_CAPFORMAT;

/* Classic 1999 IAMStreamConfig face, exposed on the classic GUID
 * 31EFAC30. 26100 KEEPS the classic vtable order (verified in
 * um\strmif.h: SetFormat@3, GetFormat@4, GetNumberOfCapabilities@5,
 * GetStreamCaps@6), so this face and the C6E13340 face share the
 * same layout; the split exists only because 26100 reassigned
 * 31EFAC30 to IKsPropertySet and the 2026 quartz graph manager QIs
 * pins with it (Set/Get/QuerySupported). The *1999 methods therefore
 * dispatch each slot on argument shape: 2026 KS calls become a safe
 * E_PROP_SET_UNSUPPORTED no-op, classic calls (VLC, MPC-BE) run the
 * real implementation. Method names here are ABI-irrelevant; only
 * the vtable order matters. */
struct IAMStreamConfig1999 : public IUnknown
{
    /* 2026 IKsPropertySet::Set(REFGUID, ULONG, ...) occupies this same
       slot: RDX = &PropSet, R8 = PropID. The classic GetFormat passes
       only ppmt (ulPropId is garbage then, never read on the classic
       path). */
    virtual HRESULT STDMETHODCALLTYPE GetFormat1999(AM_MEDIA_TYPE **ppmt, ULONG ulPropId) = 0;
    /* 2026 IKsPropertySet::Get(REFGUID, ULONG, LPVOID, ULONG, LPBYTE,
       ULONG, LPVOID, ULONG, ULONG*) shares this slot: RDX = &PropSet
       (piCount), R8 = PropId (piSize), R9 = pPropertySets, args 5-9
       on the stack. The classic 1999 call passes only the first two
       arguments; the rest is garbage then and is never read on the
       classic path. */
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfCapabilities1999(
        int *piCount, int *piSize,
        void *pPropertySets, ULONG PropertySetLength,
        void *pInstance, ULONG InstanceLength,
        void *pPropertyData, ULONG PropertyDataLength,
        ULONG *pBytesReturned) = 0;
    /* 64-BIT first parameter: the 2026
       IKsPropertySet::QuerySupported(REFGUID, ULONG, ULONG*) ABI puts
       &PropSet (a full 64-bit pointer) in RDX. A 32-bit `int` here
       truncates it and the sign-extending cast back to a pointer
       corrupts the address (AV). Classic GetStreamCaps passes a small
       index, which fits fine. */
    virtual HRESULT STDMETHODCALLTYPE GetStreamCaps1999(LONGLONG iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetFormat1999(AM_MEDIA_TYPE *pmt) = 0;
};

/* Classic IAMVideoDevice (1999). The 26100 SDK removed it (its GUID
 * 37D84F60 was reassigned to IPersistPropertyBag); declare the stable
 * 11-method vtable locally. */
struct IAMVideoDevice : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetCapabilities(YC76_VIDEOCAPS *pCap) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfCaptureFormats(int *piFormats) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCaptureFormat(int iFormat, YC76_CAPFORMAT *pFormat) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCaptureFormat(int iFormat, LPCSTR sFormat) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCaptureSizes(int iFormat, YC76_CAPSIZE *pSize) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPreviewResolution(LPCSTR sDevice, LPSTR pName) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPreviewScale(LPCSTR sDevice, BOOL fScale) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPreviewWindow(LPCSTR sDevice, HWND hWnd) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCaptureSetup(LPCSTR sDevice, CAPSTATUS *pStatus) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCaptureSetup(LPCSTR sDevice, CAPSTATUS *pStatus) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVideoPinName(LPCSTR sDevice, LPSTR pName, int cchName) = 0;
};

/* Filter name */
#define FILTER_NAME         L"Intel YC76 Digital Color Camera"
#define FILTER_UNIQUE_NAME   L"YC76Webcam"

/* Supported formats */
#define YC76_FORMAT_YUY2    0
#define YC76_FORMAT_YV12    1
#define YC76_NUM_FORMATS    2

/* Supported resolutions */
typedef struct {
    int width;
    int height;
    int fps;
} yc76_resolution_t;

/* 160 wide is delivered at its true validated size 160x136: the 160-wide
   sensor modes read out 136 rows (160x120b, 85 x 384-byte blocks). The
   120-row variants (modes 0/1/4) are not block aligned and decode
   distorted. 136 rows / 115,200-byte 320x240 are the validated shapes.

   FPS values are the USB full-speed isochronous bandwidth ceiling, not
   the sensor's nominal rate: EP 0x82 delivers one 384-byte isoc packet
   per 1 ms frame = 384,000 B/s, and a frame costs width*height*3/2
   bytes. 160x136 (32,640 B) caps at 11.7 fps, 176x144 (38,016 B) at
   10.1 fps, 320x240 (115,200 B) at 3.3 fps (measured 11.5 / ~10 / 3.0).
   Advertising the nominal sensor rate made FillBuffer's sample
   timestamps run far faster than real time. */
static const yc76_resolution_t YC76_RESOLUTIONS[] = {
    { 160, 136, 11 },
    { 176, 144, 10 },
    { 320, 240, 3 },
};

#define YC76_NUM_RESOLUTIONS (sizeof(YC76_RESOLUTIONS) / sizeof(YC76_RESOLUTIONS[0]))

/* Startup resolution when no registry override exists (see the Yc76Pin
   constructor: HKCU\Software\YC76Webcam\Resolution / \Format). MPC-BE and
   VLC expose no UI for a source filter's resolutions, so the pin's
   compiled-in default is what the player sees.
   2026-12-10 (revised): default is 0 = 160x136. The user asked for
   320x240 (index 2) and it works (mode 11, priv 0x06), but on this 1997
   CCD 320x240 costs 3 fps (USB isoc ceiling) and shows the sensor's
   chroma fringing on every high-contrast edge at 4x the pixel count -
   the player screenshots read as "distorted". 160x136 delivers the same
   scene at 11 fps and looks webcam-like. 320x240 remains one registry
   value away: HKCU\Software\YC76Webcam\Resolution = 2. */
#define YC76_DEFAULT_RES_INDEX 0

/* 100ns ticks per second */
#define YC76_TICKS_PER_SEC   10000000L

/* FillBuffer stall guard (2026-12-10 hang fix): a live source waits
   indefinitely for frames, but "indefinitely" must stay BOUNDED per
   FillBuffer call. The 100 ms wait chunks only bound the wait - the
   base class runs CheckRequest between FillBuffer calls, never inside
   one, so a stream that stops producing frames would wedge the worker
   thread here forever: CMD_STOP/CMD_EXIT could never be processed and
   every graph close would hang in CSourceStream::Inactive -> Stop ->
   CallWorker (the OBS AppHangB1 of 2026-12-10 23:02). After this many
   ms without a frame FillBuffer returns S_FALSE (EOS); DoBuffer-
   ProcessingLoop then unwinds to the command loop and the whole
   Stop/Exit/Close chain completes. The window dwarfs the slowest
   mode's frame interval (320x240 @ 3 fps = 333 ms) plus the post-
   stream-on warm-up transient, so it never fires on a live stream. */
#define YC76_FILL_STALL_TIMEOUT_MS 5000

/* Camera adjustments use the standard IAMVideoProcAmp face
   (C6E13360-30AC-11D0-A18C-00A0C9118956) with the SDK's VideoProcAmp_*
   property numbers (strmif.h: Brightness/Contrast/Saturation/Sharpness/
   WhiteBalance). The earlier IAMCameraControl face (C6E13370) mapped
   brightness/contrast/... onto the classic CameraControl numbers
   (Pan/Tilt/Zoom/...) - non-standard, and no player ever surfaced it;
   replaced 2026-12-10. The Konica registers are plain values (no auto
   mode), so the face advertises VideoProcAmp_Flags_Manual only. */

/* ========================================================================
 * Yc76Pin - Output pin
 * ======================================================================== */

class Yc76Pin : public CSourceStream
                 , public IAMStreamConfig
                 , public IAMStreamConfig1999
                 , public IAMVideoControl
                 , public IAMVideoProcAmp
{
public:
    Yc76Pin(HRESULT *phr, CSource *pFilter);
    virtual ~Yc76Pin();

    /* Outer-nondelegating IUnknown (via the COM object itself) so the
       extra IUnknown paths from IAMStreamConfig/IAMVideoControl
       (which CBasePin's DECLARE_IUNKNOWN does not cover) are concrete. */
    DECLARE_IUNKNOWN;

    /* Current negotiated format (read-only; used by the filter's
       IAMVideoDevice implementation). */
    int CurrentWidth(void) const { return m_width; }
    int CurrentHeight(void) const { return m_height; }
    int CurrentFps(void) const { return m_fps; }

    /* IAMStreamConfig (2026 layout, GUID C6E13340 - 2026 callers only) */
    HRESULT WINAPI SetFormat(AM_MEDIA_TYPE *pmt) override;
    HRESULT WINAPI GetFormat(AM_MEDIA_TYPE **ppmt) override;
    HRESULT WINAPI GetNumberOfCapabilities(int *piCount, int *piSize) override;
    HRESULT WINAPI GetStreamCaps(int iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC) override;

    /* IAMStreamConfig1999 (1999 layout, GUID 31EFAC30). Slots 3-5
       double as IKsPropertySet Set/Get/QuerySupported for 2026 callers
       hitting the same GUID; each entry dispatches on the argument
       shape (see the .cpp) and routes 2026 KS calls to a safe no-op. */
    HRESULT WINAPI GetFormat1999(AM_MEDIA_TYPE **ppmt, ULONG ulPropId) override;
    HRESULT WINAPI GetNumberOfCapabilities1999(
        int *piCount, int *piSize,
        void *pPropertySets, ULONG PropertySetLength,
        void *pInstance, ULONG InstanceLength,
        void *pPropertyData, ULONG PropertyDataLength,
        ULONG *pBytesReturned) override;
    HRESULT WINAPI GetStreamCaps1999(LONGLONG iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC) override;
    HRESULT WINAPI SetFormat1999(AM_MEDIA_TYPE *pmt) override;

    /* IAMVideoControl */
    HRESULT WINAPI GetCaps(IPin *pPin, long *pCapsFlags) override;
    HRESULT WINAPI SetMode(IPin *pPin, long Mode) override;
    HRESULT WINAPI GetMode(IPin *pPin, long *pMode) override;
    HRESULT WINAPI GetCurrentActualFrameRate(IPin *pPin, LONGLONG *pActualFrameRate) override;
    HRESULT WINAPI GetMaxAvailableFrameRate(IPin *pPin, long iIndex, SIZE Dimensions, LONGLONG *pMaxRate) override;
    HRESULT WINAPI GetFrameRateList(IPin *pPin, long iIndex, SIZE Dimensions, long *pListSize, LONGLONG **pFrameRates) override;

    /* IAMVideoProcAmp (C6E13360): standard camera adjustments
       (brightness / contrast / saturation / sharpness / white balance)
       backed by the Konica register map. */
    HRESULT WINAPI GetRange(long Property, long *pMin, long *pMax,
                            long *pSteppingDelta, long *pDefault,
                            long *pCapsFlags) override;
    HRESULT WINAPI Set(long Property, long lValue, long Flags) override;
    HRESULT WINAPI Get(long Property, long *lValue, long *Flags) override;

    /* Called from the filter's IAMVideoDevice::SetCaptureFormat. */
    HRESULT SelectFormat(int resIndex, int fmtIndex);

protected:
    /* CSourceStream overrides */
    HRESULT FillBuffer(IMediaSample *pSamp) override;
    HRESULT OnThreadCreate(void) override;
    HRESULT OnThreadDestroy(void) override;

    /* Media type negotiation */
    HRESULT GetMediaType(int iPosition, CMediaType *pMediaType) override;   /* single type */
    /* 1-arg "current type" (the connected type, as set by
       SetMediaType). */
    HRESULT GetMediaType(CMediaType *pMediaType) override;
    /* Dual-era negotiation (see the YC76_*_1996 constants in the
       .cpp): the base CSourceStream::CheckMediaType exact-matches
       the 1-arg GetMediaType and would reject the classic 1996/1999
       GUID variants that 1996-era receivers (the 1996
       VideoRenderer) propose; this accepts both families. */
    HRESULT CheckMediaType(const CMediaType *pmt) override;
    HRESULT SetMediaType(const CMediaType *pmt) override;
    HRESULT DecideBufferSize(IMemAllocator *pAlloc, ALLOCATOR_PROPERTIES *ppropInputRequest) override;

    /* IPin interfaces exposed via the base class */
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, __deref_out void **ppv) override;
    STDMETHODIMP_(ULONG) NonDelegatingAddRef() override;
    STDMETHODIMP_(ULONG) NonDelegatingRelease() override;

private:
    /* Current format */
    int m_width;
    int m_height;
    int m_fps;
    int m_formatIndex;  /* YC76_FORMAT_YUY2 or YC76_FORMAT_YV12 */

    /* Configured format (registry HKCU\Software\YC76Webcam or the
       compiled default), fixed once in the ctor and never changed by
       caller requests: negotiation converges on it (2026-12-10, see
       the SetFormat policy comment in the .cpp). */
    int m_cfgResIndex;
    int m_cfgFmtIndex;
    CMediaType m_mt;
    REFERENCE_TIME m_rtFrameLength;

    /* USB device state (owned here, driven by OnThreadCreate/Destroy) */
    yc76_dev_t m_dev;
    BOOL m_bUsbStarted;
    /* TRUE once THIS instance registered the global frame callback
       (OTC step 6). The callback is global in yc76_stream.c, so
       Teardown may only clear what THIS instance registered -
       throw-away enumeration instances (usb_started=0) must never
       clear a concurrent stream's callback (2026-12-10 frame-death
       bug: an enumeration burst's teardown stopped frame delivery
       mid-session, which then wedged graph close). */
    BOOL m_bCallbackSet;

    /* Frame delivery state */
    CCritSec m_csQueue;
    BYTE *m_frameBuffer;      /* converted frame, owned by the pin */
    DWORD m_frameLength;
    HANDLE m_hFrameEvent;     /* signalled on every complete frame */
    BOOL m_bNewFrame;
    REFERENCE_TIME m_rtStart; /* incremental sample timing */

    /* Scratch buffers for conversion (owned by the pin) */
    BYTE *m_pYPlane;   /* width * height */
    BYTE *m_pUPlane;   /* (width/2) * (height/2) */
    BYTE *m_pVPlane;   /* (width/2) * (height/2) */

    /* Static callback registered with the USB layer; user_data = this */
    static void FrameCallback(const uint8_t *data, size_t len, uint8_t frame_num, void *user_data);

    void InitMediaType(void);
    void Teardown(void);
    void ApplyFormat(int width, int height, int fps, int formatIndex);
    HRESULT FindModeForFormat(uint8_t *pModeIndex) const;
    /* Enumeration rotation: GetStreamCaps index 0 = configured
       format, the remaining table entries follow (2026-12-10). */
    void EnumEntry(int iIndex, int *pResIndex, int *pFmtIndex) const;
};

/* ========================================================================
 * Yc76SourceFilter - Main filter
 * ======================================================================== */

class Yc76SourceFilter : public CSource
                         , public IAMFilterMiscFlags
                         , public IKsPropertySet
                         , public IAMVideoDevice
                         , public IAMVideoProcAmp
{
public:
    static CUnknown * WINAPI CreateInstance(LPUNKNOWN pUnk, HRESULT *phr);
    DECLARE_IUNKNOWN;

    /* IAMFilterMiscFlags */
    ULONG WINAPI GetMiscFlags(void) override { return AM_FILTER_MISC_FLAGS_IS_SOURCE; }

    /* IAMVideoDevice (classic; third-party players and the camera UIs
       QI it to get device name / format list / preview metadata). */
    HRESULT WINAPI GetCapabilities(YC76_VIDEOCAPS *pCap) override;
    HRESULT WINAPI GetNumberOfCaptureFormats(int *piFormats) override;
    HRESULT WINAPI GetCaptureFormat(int iFormat, YC76_CAPFORMAT *pFormat) override;
    HRESULT WINAPI SetCaptureFormat(int iFormat, LPCSTR sFormat) override;
    HRESULT WINAPI GetCaptureSizes(int iFormat, YC76_CAPSIZE *pSize) override;
    HRESULT WINAPI GetPreviewResolution(LPCSTR sDevice, LPSTR pName) override;
    HRESULT WINAPI SetPreviewScale(LPCSTR sDevice, BOOL fScale) override;
    HRESULT WINAPI SetPreviewWindow(LPCSTR sDevice, HWND hWnd) override;
    HRESULT WINAPI GetCaptureSetup(LPCSTR sDevice, CAPSTATUS *pStatus) override;
    HRESULT WINAPI SetCaptureSetup(LPCSTR sDevice, CAPSTATUS *pStatus) override;
    HRESULT WINAPI GetVideoPinName(LPCSTR sDevice, LPSTR pName, int cchName) override;

    /* IKsPropertySet (minimal, for UVC compatibility) */
    HRESULT WINAPI Set(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData, DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData) override;
    HRESULT WINAPI Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData, DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData, DWORD *pcbReturned) override;
    HRESULT WINAPI QuerySupported(REFGUID guidPropSet, DWORD dwPropID, DWORD *pTypeSupport) override;

    /* IAMVideoProcAmp: delegates to the pin (which owns the USB
       device). Some players QI the controls on the filter. */
    HRESULT WINAPI GetRange(long Property, long *pMin, long *pMax,
                            long *pSteppingDelta, long *pDefault,
                            long *pCapsFlags) override;
    HRESULT WINAPI Set(long Property, long lValue, long Flags) override;
    HRESULT WINAPI Get(long Property, long *lValue, long *Flags) override;

protected:
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, __deref_out void **ppv) override;
    STDMETHODIMP_(ULONG) NonDelegatingAddRef() override;
    STDMETHODIMP_(ULONG) NonDelegatingRelease() override;

private:
    Yc76SourceFilter(LPUNKNOWN pUnk, HRESULT *phr);
    ~Yc76SourceFilter();

    Yc76Pin *m_pPin;
};

#endif /* YC76FILTER_H */
