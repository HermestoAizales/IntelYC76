/**
 * Yc76Filter.cpp - DirectShow Source Filter implementation
 *
 * TODO: Full implementation. This is the skeleton.
 * The actual frame delivery thread and USB integration go here.
 */

#include <windows.h>
#include <streams.h>
#include <initguid.h>
#include "Yc76Guids.h"
#include "Yc76Filter.h"

/* ========================================================================
 * Filter Registration
 * ======================================================================== */

const AMOVIESETUP_MEDIATYPE sudPinTypes = {
    &MEDIATYPE_Video,
    &MEDIASUBTYPE_YUY2
};

const AMOVIESETUP_PIN sudPins = {
    L"Output",
    FALSE,          /* Is rendered */
    TRUE,           /* Is output */
    FALSE,          /* Can have zero instances */
    FALSE,          /* Can have multiple instances */
    &CLSID_NULL,    /* Connects to filter */
    NULL,           /* Connects to pin */
    1,              /* Number of media types */
    &sudPinTypes
};

const AMOVIESETUP_FILTER sudYc76Filter = {
    &CLSID_Yc76SourceFilter,
    FILTER_NAME,
    MERIT_DO_NOT_USE,   /* Prefer merit normal for capture devices */
    1,                  /* Number of pins */
    &sudPins
};

/* Filter factory template */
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

/* ========================================================================
 * DLL Entry Points
 * ======================================================================== */

extern "C" BOOL WINAPI DllMain(HINSTANCE hModule, DWORD dwReason, LPVOID lpReserved)
{
    if (dwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

STDAPI DllRegisterServer(void)
{
    return AMovieDllRegisterServer2(TRUE);
}

STDAPI DllUnregisterServer(void)
{
    return AMovieDllRegisterServer2(FALSE);
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv)
{
    return DllGetClassObjectImpl(rclsid, riid, ppv, g_Templates, g_cTemplates);
}

STDAPI DllCanUnloadNow(void)
{
    return DllCanUnloadNowImpl(g_cTemplates);
}

/* ========================================================================
 * Yc76SourceFilter Implementation
 * ======================================================================== */

CUnknown * WINAPI Yc76SourceFilter::CreateInstance(LPUNKNOWN pUnk, HRESULT *phr)
{
    CUnknown *pUnkRet = new Yc76SourceFilter(pUnk, phr);
    if (!pUnkRet) *phr = E_OUTOFMEMORY;
    return pUnkRet;
}

Yc76SourceFilter::Yc76SourceFilter(LPUNKNOWN pUnk, HRESULT *phr) :
    CSource(NAME("Intel YC76 Digital Color Camera"), pUnk, CLSID_Yc76SourceFilter)
{
    /* Create output pin */
    Yc76Pin *pPin = new Yc76Pin(phr, this);
    if (pPin) {
        m_paStreams = (CSourceStream **)new Yc76Pin *[1];
        m_paStreams[0] = pPin;
        m_iStreams = 1;
    }
}

Yc76SourceFilter::~Yc76SourceFilter()
{
    /* Cleanup */
}

/* ========================================================================
 * Yc76Pin Implementation (skeleton)
 * ======================================================================== */

Yc76Pin::Yc76Pin(HRESULT *phr, CSourceFilter *pFilter) :
    CSourcePin(NAME("YC76 Output"), phr, pFilter, L"Output"),
    m_width(320),
    m_height(240),
    m_fps(15),
    m_subtype(MEDIASUBTYPE_YUY2),
    m_streaming(0),
    m_thread(NULL),
    m_rtFrameLength(UNITS / 15)  /* 15 fps */
{
    m_rtLastFrame = 0;
}

Yc76Pin::~Yc76Pin()
{
    Inactive();
}

HRESULT Yc76Pin::Active(void)
{
    /* Start streaming thread */
    if (m_streaming) return S_OK;

    m_stopEvent.Reset();
    m_thread = CreateThread(NULL, 0, ThreadProcWorker, this, 0, NULL);
    if (!m_thread) return E_FAIL;

    m_streaming = 1;

    /* TODO: Initialize USB device and start isoc streaming */

    return S_OK;
}

HRESULT Yc76Pin::Inactive(void)
{
    if (!m_streaming) return S_OK;

    m_stopEvent.Set();
    if (m_thread) {
        WaitForSingleObject(m_thread, 5000);
        CloseHandle(m_thread);
        m_thread = NULL;
    }

    m_streaming = 0;
    return S_OK;
}

DWORD WINAPI Yc76Pin::ThreadProcWorker(LPVOID lpParameter)
{
    Yc76Pin *pThis = (Yc76Pin *)lpParameter;
    pThis->ThreadProc();
    return 0;
}

void Yc76Pin::ThreadProc(void)
{
    /* Main streaming loop:
     * 1. Wait for USB frame from YC76 camera
     * 2. Convert KONICA420 → YUY2 or YV12
     * 3. Deliver frame to DirectShow pin
     * 4. Sleep until next frame time
     */

    while (m_stopEvent.Check() == FALSE) {
        /* TODO: Get frame from USB stream */
        /* TODO: DeliverFrame(yuv_data, len, start, stop) */

        Sleep(1000 / m_fps);  /* Simple timing — use event-based in production */
    }
}

HRESULT Yc76Pin::DeliverFrame(const uint8_t *yuv_data, size_t len,
                              REFERENCE_TIME start, REFERENCE_TIME stop)
{
    IMediaSample *pSample;
    BYTE *pBuffer;
    long cLength = (long)len;

    HRESULT hr = GetDeliveryBuffer(&pSample, NULL, NULL, 0);
    if (FAILED(hr)) return hr;

    pSample->GetPointer(&pBuffer);

    /* Copy frame data */
    memcpy(pBuffer, yuv_data, min(cLength, pSample->GetSize()));

    pSample->SetActualDataLength(cLength);
    pSample->SetTime(&start, &stop);
    pSample->SetSyncPoint(TRUE);

    hr = Deliver(pSample);
    pSample->Release();

    return hr;
}

/* IAMStreamConfig implementation (simplified) */
STDMETHODIMP Yc76Pin::SetFormat(AM_MEDIA_TYPE *pmt)
{
    if (!pmt) return E_POINTER;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    if (!pvi) return E_INVALIDARG;

    m_width = pvi->bmiHeader.biWidth;
    m_height = pvi->bmiHeader.biHeight;
    m_fps = (int)(10000000 / pvi->AvgTimePerFrame);

    m_mt.Set(*pmt);
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetFormat(AM_MEDIA_TYPE **ppmt)
{
    if (!ppmt) return E_POINTER;

    *ppmt = CreateMediaType(&m_mt);
    return *ppmt ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP Yc76Pin::GetNumberOfCapabilities(int *piCount, int *piSize)
{
    if (!piCount || !piSize) return E_POINTER;

    *piCount = 3;  /* 160x120, 176x144, 320x240 */
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetStreamCaps(int iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC)
{
    /* TODO: Return actual capabilities for each mode */
    return E_NOTIMPL;
}

/* IAMVideoControl */
STDMETHODIMP Yc76Pin::GetCaps(IPin *pPin, long *pCapsFlags)
{
    *pCapsFlags = 0;  /* Basic support */
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetCurrentActualFrameRate(IPin *pPin, long *pActualFrameRate)
{
    *pActualFrameRate = m_fps;
    return S_OK;
}

/* Buffer negotiation */
HRESULT Yc76Pin::DecideBufferSize(IMemAllocator *pAlloc, ALLOCATOR_PROPERTIES *ppropInputRequest)
{
    ALLOCATOR_PROPERTIES actual;
    HRESULT hr;

    ppropInputRequest->cBuffers = 4;
    ppropInputRequest->cbBuffer = m_width * m_height * 2;  /* YUY2 = 2 bytes/pixel */

    hr = pAlloc->SetProperties(ppropInputRequest, &actual);
    return hr;
}

HRESULT Yc76Pin::CheckMediaType(const CMediaType *pmt)
{
    if (pmt->majortype != MEDIATYPE_Video) return E_INVALIDARG;
    if (pmt->subtype != MEDIASUBTYPE_YUY2 && pmt->subtype != MEDIASUBTYPE_YV12) return E_INVALIDARG;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    if (!pvi) return E_INVALIDARG;

    if (pvi->bmiHeader.biWidth != m_width || pvi->bmiHeader.biHeight != m_height)
        return E_INVALIDARG;

    return S_OK;
}

HRESULT Yc76Pin::SetMediaType(const CMediaType *pmt)
{
    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    if (pvi) {
        m_width = pvi->bmiHeader.biWidth;
        m_height = pvi->bmiHeader.biHeight;
        m_rtFrameLength = pvi->AvgTimePerFrame;
    }
    return S_OK;
}
