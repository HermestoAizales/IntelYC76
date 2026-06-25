/**
 * Yc76Filter.h - DirectShow Source Filter for Intel YC76 camera
 *
 * Exposes the YC76 camera as a DirectShow capture device.
 * Compatible with Windows Camera app, Teams, Zoom, etc.
 *
 * Build with Visual Studio + Windows SDK + WDK.
 * Requires DirectShow BaseClasses (strmbase.lib).
 */

#ifndef YC76FILTER_H
#define YC76FILTER_H

#include <streams.h>
#include <strmif.h>
#include <videoacc.h>
#include <dvdmedia.h>
#include "Yc76Guids.h"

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

static const yc76_resolution_t YC76_RESOLUTIONS[] = {
    { 160, 120, 15 },
    { 176, 144, 15 },
    { 320, 240, 10 },
};

#define YC76_NUM_RESOLUTIONS (sizeof(YC76_RESOLUTIONS) / sizeof(YC76_RESOLUTIONS[0]))

/* ========================================================================
 * Yc76Pin - Output pin
 * ======================================================================== */

class Yc76Pin : public CSourcePin
                 , public IAMStreamConfig
                 , public IAMVideoControl
{
public:
    Yc76Pin(HRESULT *phr, CSource *pFilter);
    virtual ~Yc76Pin();

    /* IUnknown */
    DECLARE_IUNKNOWN;

    /* IAMStreamConfig */
    HRESULT WINAPI SetFormat(AM_MEDIA_TYPE *pmt) override;
    HRESULT WINAPI GetFormat(AM_MEDIA_TYPE **ppmt) override;
    HRESULT WINAPI GetNumberOfCapabilities(int *piCount, int *piSize) override;
    HRESULT WINAPI GetStreamCaps(int iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC) override;

    /* IAMVideoControl */
    HRESULT WINAPI GetCaps(IPin *pPin, long *pCapsFlags) override;
    HRESULT WINAPI GetCurrentActualFrameRate(IPin *pPin, long *pActualFrameRate) override;
    HRESULT WINAPI GetMaxAvailableFrameRate(IPin *pPin, int iIndex, long *pMaxRate) override;

    /* CBasePin overrides */
    HRESULT Active(void) override;
    HRESULT Inactive(void) override;
    HRESULT DecideBufferSize(IMemAllocator *pAlloc, ALLOCATOR_PROPERTIES *ppropInputRequest) override;
    HRESULT CheckMediaType(const CMediaType *pmt) override;
    HRESULT SetMediaType(const CMediaType *pmt) override;

    /* Frame delivery (called from USB thread) */
    HRESULT DeliverFrame(BYTE *data, DWORD length, REFERENCE_TIME rtStart, REFERENCE_TIME rtStop);

    /* USB integration */
    HRESULT StartUsbStream(void);
    void StopUsbStream(void);

private:
    /* Current format */
    int m_width;
    int m_height;
    int m_fps;
    int m_formatIndex;  /* YUY2 or YV12 */
    CMediaType m_mt;

    /* USB stream state */
    HANDLE m_hUsbThread;
    HANDLE m_hStopEvent;
    CRITICAL_SECTION m_csQueue;

    /* Frame queue (simple) */
    BYTE *m_frameBuffer;
    DWORD m_frameLength;
    REFERENCE_TIME m_rtStart;
    REFERENCE_TIME m_rtStop;
    BOOL m_bNewFrame;

    /* Frame timing */
    REFERENCE_TIME m_rtFrameLength;

    /* Thread */
    static DWORD WINAPI UsbThreadProc(LPVOID lpParam);
    void UsbThread(void);

    /* Format helpers */
    void InitMediaType(void);
    void UpdateMediaType(void);
};

/* ========================================================================
 * Yc76SourceFilter - Main filter
 * ======================================================================== */

class Yc76SourceFilter : public CSource
                         , public IAMFilterMiscFlags
                         , public IKsPropertySet
{
public:
    static CUnknown * WINAPI CreateInstance(LPUNKNOWN pUnk, HRESULT *phr);
    DECLARE_IUNKNOWN;

    /* IAMFilterMiscFlags */
    ULONG WINAPI GetMiscFlags(void) override { return AM_FILTER_MISC_FLAGS_IS_SOURCE; }

    /* IKsPropertySet (minimal, for UVC compatibility) */
    HRESULT WINAPI Set(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData, DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData) override;
    HRESULT WINAPI Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData, DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData, DWORD *pcbReturned) override;
    HRESULT WINAPI QuerySupported(REFGUID guidPropSet, DWORD dwPropID, DWORD *pTypeSupport) override;

    /* USB device management */
    HRESULT InitializeDevice(void);
    void ReleaseDevice(void);

private:
    Yc76SourceFilter(LPUNKNOWN pUnk, HRESULT *phr);
    ~Yc76SourceFilter();

    Yc76Pin *m_pPin;
};

#endif /* YC76FILTER_H */
