/**
 * Yc76Filter.h - DirectShow Source Filter for Intel YC76 camera
 *
 * This filter exposes the YC76 camera as a DirectShow capture device,
 * making it available to all Windows applications (Camera, Teams, Zoom, etc.)
 *
 * Architecture:
 *   YC76 USB Hardware → libusb (via WinUSB) → Yc76Filter → DirectShow Pin → App
 */

#ifndef YC76FILTER_H
#define YC76FILTER_H

#include <streams.h>
#include "Yc76Guids.h"

/* Filter name for registry */
#define FILTER_NAME L"Intel YC76 Digital Color Camera"

/* Yc76SourceFilter - Main filter object */
class Yc76SourceFilter : public CSource, public IAMFilterMiscFlags {
public:
    /* IUnknown */
    static CUnknown * WINAPI CreateInstance(LPUNKNOWN pUnk, HRESULT *phr);
    DECLARE_IUNKNOWN;

    /* IAMFilterMiscFlags */
    ULONG STDMETHODCALLTYPE GetMiscFlags(void) {
        return AM_FILTER_MISC_FLAGS_IS_SOURCE;
    }

    /* Interface for pin creation */
    virtual HRESULT InitUsbDevice();
    virtual void ReleaseUsbDevice();
    virtual HRESULT DeliverFrame(const uint8_t *data, size_t len);

private:
    Yc76SourceFilter(LPUNKNOWN pUnk, HRESULT *phr);
    ~Yc76SourceFilter();
};

/* Yc76Pin - Output pin that delivers video frames */
class Yc76Pin : public CSourcePin, public IAMStreamConfig, public IAMVideoControl {
public:
    /* IUnknown */
    HRESULT WINAPI QueryInterface(REFIID riid, void **ppv);
    ULONG WINAPI AddRef();
    ULONG WINAPI Release();

    /* IAMStreamConfig */
    HRESULT STDMETHODCALLTYPE SetFormat(AM_MEDIA_TYPE *pmt);
    HRESULT.sourceforge GetFormat(AM_MEDIA_TYPE **ppmt);
    HRESULT GetNumberOfCapabilities(int *piCount, int *piSize);
    HRESULT GetStreamCaps(int iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC);

    /* IAMVideoControl */
    HRESULT WINAPI GetCaps(IPin *pPin, long *pCapsFlags);
    HRESULT GetCurrentActualFrameRate(IPin *pPin, long *pActualFrameRate);

    /* Pin lifecycle */
    HRESULT Active(void);
    HRESULT Inactive(void);
    HRESULT DecideBufferSize(IMemAllocator *pAlloc, ALLOCATOR_PROPERTIES *ppropInputRequest);
    HRESULT CheckMediaType(const CMediaType *pmt);
    HRESULT SetMediaType(const CMediaType *pmt);

    /* Frame delivery */
    HRESULT DeliverFrame(const uint8_t *yuv_data, size_t len, REFERENCE_TIME start, REFERENCE_TIME stop);
    void ThreadProc(void);

private:
    Yc76Pin(HRESULT *phr, CSourceFilter *pFilter);
    ~Yc76Pin();

    /* Current format */
    int m_width;
    int m_height;
    int m_fps;
    GUID m_subtype;    /* MEDIASUBTYPE_YUY2 or MEDIASUBTYPE_YV12 */

    /* USB stream state */
    int m_streaming;
    HANDLE m_thread;
    CAMEvent m_stopEvent;

    /* Frame timing */
    REFERENCE_TIME m_rtFrameLength;
    REFERENCE_TIME m_rtLastFrame;
};

#endif /* YC76FILTER_H */
