/**
 * Yc76Filter.cpp - DirectShow Source Filter implementation
 *
 * This is the DirectShow filter that exposes the Intel YC76 camera
 * as a standard Windows webcam device.
 *
 * Build requirements:
 *   - Visual Studio 2022
 *   - Windows SDK (10.0.22621.0+)
 *   - WDK (matching SDK)
 *   - DirectShow BaseClasses (strmbase.lib)
 *
 * Register: regsvr32 yc76filter.dll
 * Unregister: regsvr32 /u yc76filter.dll
 */

#include <windows.h>
#include <streams.h>
#include <strmif.h>
#include <initguid.h>
#include <dvdmedia.h>
#include "Yc76Guids.h"
#include "Yc76Filter.h"

/* ========================================================================
 * Filter Registration Tables
 * ======================================================================== */

/* Media types supported */
const AMOVIESETUP_MEDIATYPE sudOpPinTypes = {
    &MEDIATYPE_Video,       /* Major type */
    &MEDIASUBTYPE_NULL      /* Sub type (will be set dynamically) */
};

/* Pin definition */
const AMOVIESETUP_PIN sudPins[] = {
    {
        YC76_PIN_NAME,          /* Pin name */
        FALSE,                  /* Is rendered */
        TRUE,                   /* Is output */
        FALSE,                  /* Can have zero instances */
        FALSE,                  /* Can have multiple instances */
        &CLSID_NULL,            /* Connects to filter */
        NULL,                   /* Connects to pin */
        YC76_NUM_FORMATS,       /* Number of media types */
        &sudOpPinTypes          /* Media types */
    }
};

/* Filter definition */
const AMOVIESETUP_FILTER sudYc76Filter = {
    &CLSID_Yc76SourceFilter,   /* CLSID */
    FILTER_NAME,                /* Name */
    MERIT_DO_NOT_USE,           /* Merit */
    1,                          /* Number of pins */
    sudPins                     /* Pin info */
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
 * Yc76Pin Implementation
 * ======================================================================== */

Yc76Pin::Yc76Pin(HRESULT *phr, CSource *pFilter) :
    CSourcePin(NAME("YC76Pin"), phr, pFilter, YC76_PIN_NAME),
    m_width(320),
    m_height(240),
    m_fps(10),
    m_formatIndex(YC76_FORMAT_YUY2),
    m_hUsbThread(NULL),
    m_hStopEvent(NULL),
    m_frameBuffer(NULL),
    m_frameLength(0),
    m_rtStart(0),
    m_rtStop(0),
    m_bNewFrame(FALSE),
    m_rtFrameLength(UNITS / 10)
{
    InitializeCriticalSection(&m_csQueue);
    InitMediaType();
}

Yc76Pin::~Yc76Pin()
{
    Inactive();
    DeleteCriticalSection(&m_csQueue);
}

/* IAMStreamConfig */
STDMETHODIMP Yc76Pin::SetFormat(AM_MEDIA_TYPE *pmt)
{
    if (!pmt) return E_POINTER;

    CAutoLock lock(&m_csQueue);

    /* Validate */
    if (pmt->majortype != MEDIATYPE_Video) return E_INVALIDARG;
    if (pmt->subtype != MEDIASUBTYPE_YUY2 && pmt->subtype != MEDIASUBTYPE_YV12) return E_INVALIDARG;

    if (pmt->formattype == FORMAT_VideoInfo) {
        VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
        if (pvi) {
            m_width = pvi->bmiHeader.biWidth;
            m_height = abs(pvi->bmiHeader.biHeight);
            m_fps = (int)(10000000 / pvi->AvgTimePerFrame);
            m_rtFrameLength = pvi->AvgTimePerFrame;
        }
    }

    m_mt.Set(*pmt);
    UpdateMediaType();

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
    *piCount = YC76_NUM_RESOLUTIONS * YC76_NUM_FORMATS;
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetStreamCaps(int iIndex, AM_MEDIA_TYPE **ppmt, BYTE *pSCC)
{
    if (!ppmt) return E_POINTER;

    int resIndex = iIndex / YC76_NUM_FORMATS;
    int fmtIndex = iIndex % YC76_NUM_FORMATS;

    if (resIndex >= YC76_NUM_RESOLUTIONS) return E_INVALIDARG;

    *ppmt = CreateMediaType(&m_mt);
    if (!*ppmt) return E_OUTOFMEMORY;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)(*ppmt)->pbFormat;
    if (pvi) {
        pvi->bmiHeader.biWidth = YC76_RESOLUTIONS[resIndex].width;
        pvi->bmiHeader.biHeight = YC76_RESOLUTIONS[resIndex].height;
        pvi->AvgTimePerFrame = UNITS / YC76_RESOLUTIONS[resIndex].fps;
    }

    if (pSCC) {
        VIDEO_STREAM_CONFIG_CAPS *pvscc = (VIDEO_STREAM_CONFIG_CAPS *)pSCC;
        ZeroMemory(pvscc, sizeof(*pvscc));
        pvscc->guid = FORMAT_VideoInfo;
        pvscc->VideoStandard = AnalogVideo_None;
        pvscc->InputSize.cx = YC76_RESOLUTIONS[resIndex].width;
        pvscc->InputSize.cy = YC76_RESOLUTIONS[resIndex].height;
    }

    return S_OK;
}

/* IAMVideoControl */
STDMETHODIMP Yc76Pin::GetCaps(IPin *pPin, long *pCapsFlags)
{
    *pCapsFlags = 0;
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetCurrentActualFrameRate(IPin *pPin, long *pActualFrameRate)
{
    *pActualFrameRate = m_fps;
    return S_OK;
}

STDMETHODIMP Yc76Pin::GetMaxAvailableFrameRate(IPin *pPin, int iIndex, long *pMaxRate)
{
    *pMaxRate = YC76_RESOLUTIONS[iIndex % YC76_NUM_RESOLUTIONS].fps;
    return S_OK;
}

/* Pin lifecycle */
HRESULT Yc76Pin::Active(void)
{
    if (m_hUsbThread) return S_OK;

    m_hStopEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!m_hStopEvent) return E_FAIL;

    m_frameBuffer = (BYTE *)CoTaskMemAlloc(m_width * m_height * 2);
    if (!m_frameBuffer) {
        CloseHandle(m_hStopEvent);
        m_hStopEvent = NULL;
        return E_OUTOFMEMORY;
    }

    m_hUsbThread = CreateThread(NULL, 0, UsbThreadProc, this, 0, NULL);
    if (!m_hUsbThread) {
        CoTaskMemFree(m_frameBuffer);
        m_frameBuffer = NULL;
        CloseHandle(m_hStopEvent);
        m_hStopEvent = NULL;
        return E_FAIL;
    }

    return S_OK;
}

HRESULT Yc76Pin::Inactive(void)
{
    if (m_hStopEvent) {
        SetEvent(m_hStopEvent);
    }

    if (m_hUsbThread) {
        WaitForSingleObject(m_hUsbThread, 5000);
        CloseHandle(m_hUsbThread);
        m_hUsbThread = NULL;
    }

    if (m_hStopEvent) {
        CloseHandle(m_hStopEvent);
        m_hStopEvent = NULL;
    }

    if (m_frameBuffer) {
        CoTaskMemFree(m_frameBuffer);
        m_frameBuffer = NULL;
    }

    return S_OK;
}

HRESULT Yc76Pin::DecideBufferSize(IMemAllocator *pAlloc, ALLOCATOR_PROPERTIES *ppropInputRequest)
{
    ALLOCATOR_PROPERTIES actual;
    HRESULT hr;

    long cbBuffer = m_width * m_height * 2;  /* YUY2 = 2 bytes/pixel */

    if (ppropInputRequest->cbBuffer < (long)cbBuffer) {
        ppropInputRequest->cbBuffer = cbBuffer;
    }
    ppropInputRequest->cBuffers = 4;

    hr = pAlloc->SetProperties(ppropInputRequest, &actual);
    return hr;
}

HRESULT Yc76Pin::CheckMediaType(const CMediaType *pmt)
{
    if (pmt->majortype != MEDIATYPE_Video) return E_INVALIDARG;
    if (pmt->subtype != MEDIASUBTYPE_YUY2 && pmt->subtype != MEDIASUBTYPE_YV12) return E_INVALIDARG;
    if (pmt->formattype != FORMAT_VideoInfo) return E_INVALIDARG;

    VIDEOINFOHEADER *pvi = (VIDEOINFOHEADER *)pmt->pbFormat;
    if (!pvi) return E_INVALIDARG;

    if (pvi->bmiHeader.biBitCount != 16 && pvi->bmiHeader.biBitCount != 12) return E_INVALIDARG;

    return S_OK;
}

HRESULT Yc76Pin::SetMediaType(const CMediaType *pmt)
{
    CAutoLock lock(&m_csQueue);
    m_mt.Set(*pmt);
    return S_OK;
}

/* Frame delivery */
HRESULT Yc76Pin::DeliverFrame(BYTE *data, DWORD length, REFERENCE_TIME rtStart, REFERENCE_TIME rtStop)
{
    IMediaSample *pSample;
    BYTE *pBuffer;

    HRESULT hr = GetDeliveryBuffer(&pSample, NULL, NULL, 0);
    if (FAILED(hr)) return hr;

    pSample->GetPointer(&pBuffer);
    long cLength = min((long)length, pSample->GetSize());

    CopyMemory(pBuffer, data, cLength);
    pSample->SetActualDataLength(cLength);
    pSample->SetTime(&rtStart, &rtStop);
    pSample->SetSyncPoint(TRUE);

    hr = Deliver(pSample);
    pSample->Release();

    return hr;
}

/* USB Thread */
DWORD WINAPI Yc76Pin::UsbThreadProc(LPVOID lpParam)
{
    Yc76Pin *pThis = (Yc76Pin *)lpParam;
    pThis->UsbThread();
    return 0;
}

void Yc76Pin::UsbThread(void)
{
    /* Main streaming loop
     *
     * TODO: Integrate with libusb for actual USB communication.
     * For now, this is a skeleton that would:
     * 1. Initialize libusb
     * 2. Find and open YC76 device
     * 3. Run startup sequence (yc76_init_device)
     * 4. Start isoc streaming (yc76_start_stream)
     * 5. In callback: convert KONICA420 → YUY2, call DeliverFrame
     * 6. On stop event: cleanup
     */

    HANDLE hEvents[] = { m_hStopEvent };
    REFERENCE_TIME rtStart = 0;

    while (TRUE) {
        DWORD waitResult = WaitForMultipleObjects(1, hEvents, FALSE, 100);

        if (waitResult == WAIT_OBJECT_0) {
            break;  /* Stop event signaled */
        }

        /* TODO: Process USB events and deliver frames */
        /* For now: placeholder for frame generation */

        rtStart += m_rtFrameLength;
    }
}

/* Format initialization */
void Yc76Pin::InitMediaType(void)
{
    VIDEOINFOHEADER *pvi;
    BITMAPINFOHEADER *pbmi;

    m_mt.SetType(&MEDIATYPE_Video);
    m_mt.SetSubtype(&MEDIASUBTYPE_YUY2);
    m_mt.SetFormatType(&FORMAT_VideoInfo);
    m_mt.SetTemporalCompression(FALSE);

    pvi = (VIDEOINFOHEADER *)m_mt.AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
    if (!pvi) return;

    pbmi = &pvi->bmiHeader;
    ZeroMemory(pbmi, sizeof(*pbmi));
    pbmi->biSize = sizeof(BITMAPINFOHEADER);
    pbmi->biWidth = m_width;
    pbmi->biHeight = m_height;
    pbmi->biPlanes = 1;
    pbmi->biBitCount = 16;  /* YUY2 */
    pbmi->biCompression = MAKEFOURCC('Y', 'U', 'Y', '2');
    pbmi->biSizeImage = m_width * m_height * 2;

    pvi->AvgTimePerFrame = m_rtFrameLength;
    pvi->rcSource.left = 0;
    pvi->rcSource.top = 0;
    pvi->rcSource.right = m_width;
    pvi->rcSource.bottom = m_height;
    pvi->rcTarget = pvi->rcSource;

    m_mt.SetSampleSize(pbmi->biSizeImage);
}

void Yc76Pin::UpdateMediaType(void)
{
    InitMediaType();
}

/* USB stream start/stop */
HRESULT Yc76Pin::StartUsbStream(void)
{
    /* TODO: Initialize libusb and start isoc transfers */
    return S_OK;
}

void Yc76Pin::StopUsbStream(void)
{
    /* TODO: Cancel and free USB transfers */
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
    m_pPin = new(std::nothrow) Yc76Pin(phr, this);
    if (m_pPin) {
        m_paStreams = (CSourceStream **)new(std::nothrow) Yc76Pin *[1];
        if (m_paStreams) {
            m_paStreams[0] = m_pPin;
            m_iStreams = 1;
        }
    }
}

Yc76SourceFilter::~Yc76SourceFilter()
{
    if (m_pPin) {
        m_pPin->Inactive();
        delete m_pPin;
        m_pPin = NULL;
    }
}

/* IKsPropertySet (minimal stub for UVC compatibility) */
STDMETHODIMP Yc76SourceFilter::Set(REFGUID guidPropSet, DWORD dwPropID,
    LPVOID pInstanceData, DWORD cbInstanceData,
    LPVOID pPropData, DWORD cbPropData)
{
    return E_PROP_SET_UNSUPPORTED;
}

STDMETHODIMP Yc76SourceFilter::Get(REFGUID guidPropSet, DWORD dwPropID,
    LPVOID pInstanceData, DWORD cbInstanceData,
    LPVOID pPropData, DWORD cbPropData, DWORD *pcbReturned)
{
    return E_PROP_ID_UNSUPPORTED;
}

STDMETHODIMP Yc76SourceFilter::QuerySupported(REFGUID guidPropSet,
    DWORD dwPropID, DWORD *pTypeSupport)
{
    return E_PROP_SET_UNSUPPORTED;
}

/* USB device management */
HRESULT Yc76SourceFilter::InitializeDevice(void)
{
    /* TODO: Initialize libusb and find YC76 device */
    return S_OK;
}

void Yc76SourceFilter::ReleaseDevice(void)
{
    /* TODO: Release USB device */
}
