/**
 * ds99.h - 1999-ABI DirectShow core interfaces
 * =============================================
 *
 * Replacement for the 1995-era um\strmif.h shipped with the reduced local
 * SDK. The system's DirectShow runtime (quartz.dll / qmgr.dll) was built
 * against the 1999 SDK: same interface GUIDs, but changed vtable layouts
 * (e.g. IPin 15 methods, IFilterGraph 8, IMediaSample 16) and a 9-field
 * AM_MEDIA_TYPE. A filter compiled against the 1995 header vtable-mismatches
 * the runtime, which is why 1995-built filters are enumerated but never
 * deliver video.
 *
 * Interface method order and GUIDs are taken verbatim from the Windows SDK
 * 10.0.19041.0 strmif.h (hughbe/windows-sdk-headers mirror), which is
 * byte-identical in vtable layout to the 1999 SDK this runtime predates:
 *
 *   ref_um_strmif.h  10.0.19041.0  (extracted blocks in ref_blocks_*.txt)
 *
 * IReferenceClock / IClock come from the 1992-stable amclock layout
 * (no amclock.h in the reduced SDK). IKsPropertySet is the 3-method
 * DirectShow form (GUID 31EFAC30-515C-11d0-A9AA-00AA0061BE93), not the
 * 1-method KS form from ks.h (14d8955c-...).
 *
 * IIDs are resolved at link time from strmiids.lib (see vcxproj).
 *
 * CLSIDs defined here are the core DirectShow COM objects whose registry
 * entries were missing on this system (restored by dssysreg.exe).
 * CLSID_SystemDeviceEnum and CLSID_VideoInputDeviceCategory come from the
 * SDK's shared\uuids.h and are NOT redefined here.
 */

#ifndef __DS99__
#define __DS99__

/* 1999 SDK header convention: baseclasses sources (e.g. wxdebug.h) gate
 * interface-dependent declarations on __strmif_h__. */
#define __strmif_h__

#include <windows.h>

/* SDK-convention macro: the [[uuid()]] attribute makes the compiler emit a
 * reference to IID_<name>, resolved from strmiids.lib at link time. */
#ifndef MIDL_INTERFACE
#define MIDL_INTERFACE(x) struct [[uuid(x)]]
#endif

#if defined(__cplusplus) && !defined(CINTERFACE)

/* ========================================================================
 * Basic typedefs
 * ======================================================================== */

#ifndef REFERENCE_TIME_DEFINED
#define REFERENCE_TIME_DEFINED
typedef LONGLONG REFERENCE_TIME;
#endif

#define CHARS_IN_GUID     39

/* Sample flags (IMediaSample::GetFlags, 1999 amstream.h) */
#define AM_SAMPLE_TYPECHANGED       0x00000001
#define AM_SAMPLE_PREROLL           0x00000002
#define AM_SAMPLE_SPLICEPOINT       0x00000004
#define AM_SAMPLE_STOPVALID         0x00000008
#define AM_SAMPLE_TIMEVALID         0x00000010
#define AM_SAMPLE_DATADISCONTINUITY 0x00000020
#define AM_SAMPLE_DATACOPY          0x00000040

/* Stream media event codes (1999 amstream.h) */
#define AM_STREAM_MEDIA   0
#define AM_STREAM_START   0x10
#define AM_STREAM_STOP    0x20
#define AM_STREAM_PAUSE   0x40
#define AM_STREAM_PREROLL 0x80

/* IPinFlowControl (1999 amstream.h) */
#define AM_PIN_FLOW_CONTROL_BLOCK 0x1

/* IMemAllocator::GetBuffer flags (1999 amstream.h) */
#define AM_GBF_NOWAIT 4

/* IGraphConfig::Reconnect flags (1999 strmif.h) */
#define AM_GRAPH_CONFIG_RECONNECT_CACHE_REMOVED_FILTERS 0x00000001

/* Filter merit (registry, 1999 strmif.h) */
#define MERIT_DO_NOT_USE    (-100)
#define MERIT_NORMAL        0
#define MERIT_PREFERRED     50000
#define MERIT_REQUIRED      1000000

/* amclock handle types (defined by the 1999 amclock.h) */
typedef DWORD_PTR HEVENT;
typedef DWORD_PTR HSEMAPHORE;

/* ========================================================================
 * Forward declarations
 *
 * Must precede the structs below (FILTER_INFO / PIN_INFO hold interface
 * pointers) and all interface definitions.
 * ======================================================================== */

struct IReferenceClock;
struct IClock;
struct ICreateDevEnum;
struct IEnumMediaTypes;
struct IEnumPins;
struct IEnumFilters;
struct IEnumRegFilters;
struct IPin;
struct IPinConnection;
struct IPinFlowControl;
struct IMediaSample;
struct IMediaSample2;
struct IMemAllocator;
struct IMemAllocatorCallbackTemp;
struct IMemAllocatorNotifyCallbackTemp;
struct IMemInputPin;
struct IMediaEventSink;
struct IMediaFilter;
struct IBaseFilter;
struct IFilterGraph;
struct IGraphBuilder;
struct IFilterGraph2;
struct IQualityControl;
struct IAMovieSetup;
struct ISeekingPassThru;
struct IFilterMapper;
struct IFilterMapper2;
struct IKsPropertySet;
struct IAMFilterMiscFlags;
struct IReferenceClockTimerControl;
struct IAMClockAdjust;
struct IAMStreamControl;
struct IMediaSeeking;
struct IGraphConfig;
struct IGraphConfigCallback;
struct IAMCameraControl;

/* ========================================================================
 * Structures (1999 layout)
 * ======================================================================== */

/* 9-field media type: the 1999+ layout (majortype/subtype/.../pbFormat).
 * The 1995 6-field variant (mediatype/bFixedSize/u{cbFormat,pbFormat})
 * has DIFFERENT field offsets - do not mix. */
typedef struct _AMMediaType
{
    GUID    majortype;
    GUID    subtype;
    BOOL    bFixedSizeSamples;
    BOOL    bTemporalCompression;
    ULONG   lSampleSize;
    GUID    formattype;
    IUnknown *pUnk;
    ULONG   cbFormat;
    BYTE    *pbFormat;
} AM_MEDIA_TYPE;

typedef enum _PinDirection
{
    PINDIR_INPUT  = 0,
    PINDIR_OUTPUT = (PINDIR_INPUT + 1)
} PIN_DIRECTION;

#define MAX_PIN_NAME      128
#define MAX_FILTER_NAME   128

typedef struct _AllocatorProperties
{
    long cBuffers;
    long cbBuffer;
    long cbAlign;
    long cbPrefix;
} ALLOCATOR_PROPERTIES;

/* Sample properties (IMediaSample2::GetProperties, CBasePin) */
typedef struct tagAM_SAMPLE2_PROPERTIES
{
    DWORD          cbData;
    DWORD          dwTypeSpecificFlags;
    DWORD          dwSampleFlags;
    LONG           lActual;
    REFERENCE_TIME tStart;
    REFERENCE_TIME tStop;
    DWORD          dwStreamId;
    AM_MEDIA_TYPE *pMediaType;
    BYTE          *pbBuffer;
    LONG           cbBuffer;
} AM_SAMPLE2_PROPERTIES;

typedef enum _FilterState
{
    State_Stopped = 0,
    State_Paused  = (State_Stopped + 1),
    State_Running = (State_Paused + 1)
} FILTER_STATE;

typedef struct _FilterInfo
{
    WCHAR achName[MAX_FILTER_NAME];
    IFilterGraph *pGraph;
} FILTER_INFO;

typedef struct _PinInfo
{
    IBaseFilter *pFilter;
    PIN_DIRECTION dir;
    WCHAR achName[MAX_PIN_NAME];
} PIN_INFO;

typedef enum tagQualityMessageType
{
    Famine = 0,
    Flood  = (Famine + 1)
} QualityMessageType;

typedef struct tagQuality
{
    QualityMessageType Type;
    long Proportion;
    REFERENCE_TIME Late;
    REFERENCE_TIME TimeStamp;
} Quality;

/* IAMStreamControl */
/* typedef form: the 19041 reference's bare "enum X {...} X;" would define a
 * global variable in every C++ TU (LNK2005). Type-only, ABI-identical. */
typedef enum tagAM_STREAM_INFO_FLAGS
{
    AM_STREAM_INFO_START_DEFINED    = 0x1,
    AM_STREAM_INFO_STOP_DEFINED     = 0x2,
    AM_STREAM_INFO_DISCARDING       = 0x4,
    AM_STREAM_INFO_STOP_SEND_EXTRA  = 0x10
} AM_STREAM_INFO_FLAGS;

typedef struct AM_STREAM_INFO
{
    REFERENCE_TIME tStart;
    REFERENCE_TIME tStop;
    DWORD          dwStartCookie;
    DWORD          dwStopCookie;
    DWORD          dwFlags;
} AM_STREAM_INFO;

typedef enum _AM_FILTER_MISC_FLAGS
{
    AM_FILTER_MISC_FLAGS_IS_RENDERER = 0x1,
    AM_FILTER_MISC_FLAGS_IS_SOURCE   = 0x2
} AM_FILTER_MISC_FLAGS;

/* Filter mapper registration structures (IFilterMapper / IFilterMapper2) */

typedef struct REGFILTER
{
    CLSID  Clsid;
    LPWSTR Name;
} REGFILTER;

typedef struct REGPINTYPES
{
    const CLSID *clsMajorType;
    const CLSID *clsMinorType;
} REGPINTYPES;

typedef struct REGFILTERPINS
{
    LPWSTR strName;
    BOOL   bRendered;
    BOOL   bOutput;
    BOOL   bZero;
    BOOL   bMany;
    const CLSID *clsConnectsToFilter;
    const WCHAR *strConnectsToPin;
    UINT   nMediaTypes;
    const REGPINTYPES *lpMediaType;
} REGFILTERPINS;

typedef struct REGPINMEDIUM
{
    CLSID  clsMedium;
    DWORD  dw1;
    DWORD  dw2;
} REGPINMEDIUM;

enum
{
    REG_PINFLAG_B_ZERO     = 0x1,
    REG_PINFLAG_B_RENDERER = 0x2,
    REG_PINFLAG_B_MANY     = 0x4,
    REG_PINFLAG_B_OUTPUT   = 0x8
};

typedef struct REGFILTERPINS2
{
    DWORD  dwFlags;
    UINT   cInstances;
    UINT   nMediaTypes;
    const REGPINTYPES *lpMediaType;
    UINT   nMediums;
    const REGPINMEDIUM *lpMedium;
    const CLSID *clsPinCategory;
} REGFILTERPINS2;

typedef struct REGFILTER2
{
    DWORD dwVersion;
    DWORD dwMerit;
    union
    {
        struct
        {
            ULONG cPins;
            const REGFILTERPINS *rgPins;
        };
        struct
        {
            ULONG cPins2;
            const REGFILTERPINS2 *rgPins2;
        };
    };
} REGFILTER2;

/* Analog video standards (19041 strmif.h) */
typedef enum tagAnalogVideoStandard
{
    AnalogVideo_None        = 0,
    AnalogVideo_NTSC_M      = 0x1,
    AnalogVideo_NTSC_M_J    = 0x2,
    AnalogVideo_NTSC_433    = 0x4,
    AnalogVideo_PAL_B       = 0x10,
    AnalogVideo_PAL_D       = 0x20,
    AnalogVideo_PAL_G       = 0x40,
    AnalogVideo_PAL_H       = 0x80,
    AnalogVideo_PAL_I       = 0x100,
    AnalogVideo_PAL_M       = 0x200,
    AnalogVideo_PAL_N       = 0x400,
    AnalogVideo_PAL_60      = 0x800,
    AnalogVideo_SECAM_B     = 0x1000,
    AnalogVideo_SECAM_D     = 0x2000,
    AnalogVideo_SECAM_G     = 0x4000,
    AnalogVideo_SECAM_H     = 0x8000,
    AnalogVideo_SECAM_K     = 0x10000,
    AnalogVideo_SECAM_K1    = 0x20000,
    AnalogVideo_SECAM_L     = 0x40000,
    AnalogVideo_SECAM_L1    = 0x80000,
    AnalogVideo_PAL_N_COMBO = 0x100000
} AnalogVideoStandard;

/* Stream capabilities (IAMStreamConfig, 1999 layout) */
typedef struct tagVIDEO_STREAM_CONFIG_CAPS
{
    GUID     guid;
    ULONG    VideoStandard;
    SIZE     InputSize;
    SIZE     MinCroppingSize;
    SIZE     MaxCroppingSize;
    int      CropGranularityX;
    int      CropGranularityY;
    int      CropAlignX;
    int      CropAlignY;
    SIZE     MinOutputSize;
    SIZE     MaxOutputSize;
    int      OutputGranularityX;
    int      OutputGranularityY;
    int      StretchTapsX;
    int      StretchTapsY;
    int      ShrinkTapsX;
    int      ShrinkTapsY;
    LONGLONG MinFrameInterval;
    LONGLONG MaxFrameInterval;
    LONG     MinBitsPerSecond;
    LONG     MaxBitsPerSecond;
} VIDEO_STREAM_CONFIG_CAPS;

/* ========================================================================
 * Interfaces (1999 ABI)
 *
 * Method order exactly as in SDK 10.0.19041.0 strmif.h (= 1999 layout).
 * ======================================================================== */

/* ---- reference clock (amclock layout, stable since 1992) ---- */

EXTERN_C const IID IID_IReferenceClock;

MIDL_INTERFACE("932545a2-ca50-11cf-84f5-0020af0b192a")
IReferenceClock : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetTime(
        REFERENCE_TIME *pTime) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetTime(
        REFERENCE_TIME tBase,
        REFERENCE_TIME tTime) = 0;

    virtual HRESULT STDMETHODCALLTYPE AdjustTime(
        REFERENCE_TIME tTime,
        REFERENCE_TIME *pAdjustedTime) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetRate(
        double *pRate) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetRate(
        double NewRate) = 0;
};

EXTERN_C const IID IID_IClock;

MIDL_INTERFACE("932545a3-ca50-11cf-84f5-0020af0b192a")
IClock : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetTime(
        REFERENCE_TIME *pTime) = 0;

    virtual HRESULT STDMETHODCALLTYPE FastAdjust(
        REFERENCE_TIME rt) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetWindow(
        REFERENCE_TIME *pMin,
        REFERENCE_TIME *pMax) = 0;
};

EXTERN_C const IID IID_IReferenceClockTimerControl;

MIDL_INTERFACE("ebec459c-2eca-4d42-a8af-30df557614b8")
IReferenceClockTimerControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetDefaultTimerResolution(
        REFERENCE_TIME timerResolution) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetDefaultTimerResolution(
        REFERENCE_TIME *pTimerResolution) = 0;
};

EXTERN_C const IID IID_IAMClockAdjust;

MIDL_INTERFACE("4d5466b0-a49c-11d1-abe8-00a0c905f375")
IAMClockAdjust : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetClockDelta(
        REFERENCE_TIME rtDelta) = 0;
};

/* ---- device enumeration ---- */

EXTERN_C const IID IID_ICreateDevEnum;

MIDL_INTERFACE("29840822-5B84-11D0-BD3B-00A0C911CE86")
ICreateDevEnum : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE CreateClassEnumerator(
        REFCLSID clsidDeviceClass,
        IEnumMoniker **ppEnumMoniker,
        DWORD dwFlags) = 0;
};

/* ---- enumerators ---- */

EXTERN_C const IID IID_IEnumMediaTypes;

MIDL_INTERFACE("89c31040-846b-11ce-97d3-00aa0055595a")
IEnumMediaTypes : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Next(
        ULONG cMediaTypes,
        AM_MEDIA_TYPE **ppMediaTypes,
        ULONG *pcFetched) = 0;

    virtual HRESULT STDMETHODCALLTYPE Skip(
        ULONG cMediaTypes) = 0;

    virtual HRESULT STDMETHODCALLTYPE Reset(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Clone(
        IEnumMediaTypes **ppEnum) = 0;
};

EXTERN_C const IID IID_IEnumPins;

MIDL_INTERFACE("56a86892-0ad4-11ce-b03a-0020af0ba770")
IEnumPins : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Next(
        ULONG cPins,
        IPin **ppPins,
        ULONG *pcFetched) = 0;

    virtual HRESULT STDMETHODCALLTYPE Skip(
        ULONG cPins) = 0;

    virtual HRESULT STDMETHODCALLTYPE Reset(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Clone(
        IEnumPins **ppEnum) = 0;
};

EXTERN_C const IID IID_IEnumFilters;

MIDL_INTERFACE("56a86893-0ad4-11ce-b03a-0020af0ba770")
IEnumFilters : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Next(
        ULONG cFilters,
        IBaseFilter **ppFilter,
        ULONG *pcFetched) = 0;

    virtual HRESULT STDMETHODCALLTYPE Skip(
        ULONG cFilters) = 0;

    virtual HRESULT STDMETHODCALLTYPE Reset(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Clone(
        IEnumFilters **ppEnum) = 0;
};

EXTERN_C const IID IID_IEnumRegFilters;

MIDL_INTERFACE("56a868a4-0ad4-11ce-b03a-0020af0ba770")
IEnumRegFilters : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Next(
        ULONG cFilters,
        REGFILTER **apRegFilter,
        ULONG *pcFetched) = 0;

    virtual HRESULT STDMETHODCALLTYPE Skip(
        ULONG cFilters) = 0;

    virtual HRESULT STDMETHODCALLTYPE Reset(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Clone(
        IEnumRegFilters **ppEnum) = 0;
};

/* ---- pins (1999: 15 methods) ---- */

EXTERN_C const IID IID_IPin;

MIDL_INTERFACE("56a86891-0ad4-11ce-b03a-0020af0ba770")
IPin : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Connect(
        IPin *pReceivePin,
        const AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE ReceiveConnection(
        IPin *pConnector,
        const AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE Disconnect(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE ConnectedTo(
        IPin **pPin) = 0;

    virtual HRESULT STDMETHODCALLTYPE ConnectionMediaType(
        AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryPinInfo(
        PIN_INFO *pInfo) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryDirection(
        PIN_DIRECTION *pPinDir) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryId(
        LPWSTR *Id) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryAccept(
        const AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE EnumMediaTypes(
        IEnumMediaTypes **ppEnum) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryInternalConnections(
        IPin **apPin,
        ULONG *nPin) = 0;

    virtual HRESULT STDMETHODCALLTYPE EndOfStream(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE BeginFlush(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE EndFlush(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE NewSegment(
        REFERENCE_TIME tStart,
        REFERENCE_TIME tStop,
        double dRate) = 0;
};

EXTERN_C const IID IID_IPinConnection;

MIDL_INTERFACE("4a9a62d3-27d4-403d-91e9-89f540e55534")
IPinConnection : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE DynamicQueryAccept(
        const AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE NotifyEndOfStream(
        HANDLE hNotifyEvent) = 0;

    virtual HRESULT STDMETHODCALLTYPE IsEndPin(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE DynamicDisconnect(void) = 0;
};

EXTERN_C const IID IID_IPinFlowControl;

MIDL_INTERFACE("c56e9858-dbf3-4f6b-8119-384af2060deb")
IPinFlowControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Block(
        DWORD dwBlockFlags,
        HANDLE hEvent) = 0;
};

/* ---- media samples (1999: 16 methods) ---- */

EXTERN_C const IID IID_IMediaSample;

MIDL_INTERFACE("56a8689a-0ad4-11ce-b03a-0020af0ba770")
IMediaSample : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetPointer(
        BYTE **ppBuffer) = 0;

    virtual long STDMETHODCALLTYPE GetSize(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetTime(
        REFERENCE_TIME *pTimeStart,
        REFERENCE_TIME *pTimeEnd) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetTime(
        REFERENCE_TIME *pTimeStart,
        REFERENCE_TIME *pTimeEnd) = 0;

    virtual HRESULT STDMETHODCALLTYPE IsSyncPoint(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetSyncPoint(
        BOOL bIsSyncPoint) = 0;

    virtual HRESULT STDMETHODCALLTYPE IsPreroll(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetPreroll(
        BOOL bIsPreroll) = 0;

    virtual long STDMETHODCALLTYPE GetActualDataLength(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetActualDataLength(
        long cActual) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetMediaType(
        AM_MEDIA_TYPE **ppMediaType) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetMediaType(
        AM_MEDIA_TYPE *pMediaType) = 0;

    virtual HRESULT STDMETHODCALLTYPE IsDiscontinuity(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetDiscontinuity(
        BOOL bDiscontinuity) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetMediaTime(
        LONGLONG *pTimeStart,
        LONGLONG *pTimeEnd) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetMediaTime(
        LONGLONG *pTimeStart,
        LONGLONG *pTimeEnd) = 0;
};

EXTERN_C const IID IID_IMediaSample2;

MIDL_INTERFACE("36b73884-c2c8-11cf-8b46-00805f6cef60")
IMediaSample2 : public IMediaSample
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetProperties(
        DWORD cbProperties,
        BYTE *pbProperties) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetProperties(
        DWORD cbProperties,
        const BYTE *pbProperties) = 0;
};

/* ---- memory allocators ---- */

EXTERN_C const IID IID_IMemAllocatorNotifyCallbackTemp;

MIDL_INTERFACE("92980b30-c1de-11d2-abf5-00a0c905f375")
IMemAllocatorNotifyCallbackTemp : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE NotifyRelease(void) = 0;
};

EXTERN_C const IID IID_IMemAllocator;

MIDL_INTERFACE("56a8689c-0ad4-11ce-b03a-0020af0ba770")
IMemAllocator : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetProperties(
        ALLOCATOR_PROPERTIES *pRequest,
        ALLOCATOR_PROPERTIES *pActual) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetProperties(
        ALLOCATOR_PROPERTIES *pProps) = 0;

    virtual HRESULT STDMETHODCALLTYPE Commit(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Decommit(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetBuffer(
        IMediaSample **ppBuffer,
        REFERENCE_TIME *pStartTime,
        REFERENCE_TIME *pEndTime,
        DWORD dwFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE ReleaseBuffer(
        IMediaSample *pBuffer) = 0;
};

EXTERN_C const IID IID_IMemAllocatorCallbackTemp;

MIDL_INTERFACE("379a0cf0-c1de-11d2-abf5-00a0c905f375")
IMemAllocatorCallbackTemp : public IMemAllocator
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetNotify(
        IMemAllocatorNotifyCallbackTemp *pNotify) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetFreeCount(
        LONG *plBuffersFree) = 0;
};

EXTERN_C const IID IID_IMemInputPin;

MIDL_INTERFACE("56a8689d-0ad4-11ce-b03a-0020af0ba770")
IMemInputPin : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetAllocator(
        IMemAllocator **ppAllocator) = 0;

    virtual HRESULT STDMETHODCALLTYPE NotifyAllocator(
        IMemAllocator *pAllocator,
        BOOL bReadOnly) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetAllocatorRequirements(
        ALLOCATOR_PROPERTIES *pProps) = 0;

    virtual HRESULT STDMETHODCALLTYPE Receive(
        IMediaSample *pSample) = 0;

    virtual HRESULT STDMETHODCALLTYPE ReceiveMultiple(
        IMediaSample **pSamples,
        long nSamples,
        long *nSamplesProcessed) = 0;

    virtual HRESULT STDMETHODCALLTYPE ReceiveCanBlock(void) = 0;
};

/* ---- graph management ---- */

EXTERN_C const IID IID_IMediaEventSink;

MIDL_INTERFACE("56a868a2-0ad4-11ce-b03a-0020af0ba770")
IMediaEventSink : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Notify(
        long EventCode,
        LONG_PTR EventParam1,
        LONG_PTR EventParam2) = 0;
};

EXTERN_C const IID IID_IMediaFilter;

MIDL_INTERFACE("56a86899-0ad4-11ce-b03a-0020af0ba770")
IMediaFilter : public IPersist
{
public:
    virtual HRESULT STDMETHODCALLTYPE Stop(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Pause(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Run(
        REFERENCE_TIME tStart) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetState(
        DWORD dwMilliSecsTimeout,
        FILTER_STATE *State) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetSyncSource(
        IReferenceClock *pClock) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetSyncSource(
        IReferenceClock **pClock) = 0;
};

EXTERN_C const IID IID_IBaseFilter;

MIDL_INTERFACE("56a86895-0ad4-11ce-b03a-0020af0ba770")
IBaseFilter : public IMediaFilter
{
public:
    virtual HRESULT STDMETHODCALLTYPE EnumPins(
        IEnumPins **ppEnum) = 0;

    virtual HRESULT STDMETHODCALLTYPE FindPin(
        LPCWSTR Id,
        IPin **ppPin) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryFilterInfo(
        FILTER_INFO *pInfo) = 0;

    virtual HRESULT STDMETHODCALLTYPE JoinFilterGraph(
        IFilterGraph *pGraph,
        LPCWSTR pName) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryVendorInfo(
        LPWSTR *pVendorInfo) = 0;
};

/* 1999: 8 methods (1995 had only the first 4) */
EXTERN_C const IID IID_IFilterGraph;

MIDL_INTERFACE("56a8689f-0ad4-11ce-b03a-0020af0ba770")
IFilterGraph : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE AddFilter(
        IBaseFilter *pFilter,
        LPCWSTR pName) = 0;

    virtual HRESULT STDMETHODCALLTYPE RemoveFilter(
        IBaseFilter *pFilter) = 0;

    virtual HRESULT STDMETHODCALLTYPE EnumFilters(
        IEnumFilters **ppEnum) = 0;

    virtual HRESULT STDMETHODCALLTYPE FindFilterByName(
        LPCWSTR pName,
        IBaseFilter **ppFilter) = 0;

    virtual HRESULT STDMETHODCALLTYPE ConnectDirect(
        IPin *ppinOut,
        IPin *ppinIn,
        const AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE Reconnect(
        IPin *ppin) = 0;

    virtual HRESULT STDMETHODCALLTYPE Disconnect(
        IPin *ppin) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetDefaultSyncSource(void) = 0;
};

EXTERN_C const IID IID_IGraphBuilder;

MIDL_INTERFACE("56a868a9-0ad4-11ce-b03a-0020af0ba770")
IGraphBuilder : public IFilterGraph
{
public:
    virtual HRESULT STDMETHODCALLTYPE Connect(
        IPin *ppinOut,
        IPin *ppinIn) = 0;

    virtual HRESULT STDMETHODCALLTYPE Render(
        IPin *ppinOut) = 0;

    virtual HRESULT STDMETHODCALLTYPE RenderFile(
        LPCWSTR lpcwstrFile,
        LPCWSTR lpcwstrPlayList) = 0;

    virtual HRESULT STDMETHODCALLTYPE AddSourceFilter(
        LPCWSTR lpcwstrFileName,
        LPCWSTR lpcwstrFilterName,
        IBaseFilter **ppFilter) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetLogFile(
        DWORD_PTR hFile) = 0;

    virtual HRESULT STDMETHODCALLTYPE Abort(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE ShouldOperationContinue(void) = 0;
};

EXTERN_C const IID IID_IFilterGraph2;

MIDL_INTERFACE("36b73882-c2c8-11cf-8b46-00805f6cef60")
IFilterGraph2 : public IGraphBuilder
{
public:
    virtual HRESULT STDMETHODCALLTYPE AddSourceFilterForMoniker(
        IMoniker *pMoniker,
        IBindCtx *pCtx,
        LPCWSTR lpcwstrFilterName,
        IBaseFilter **ppFilter) = 0;

    virtual HRESULT STDMETHODCALLTYPE ReconnectEx(
        IPin *ppin,
        const AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE RenderEx(
        IPin *pPinOut,
        DWORD dwFlags,
        DWORD *pvContext) = 0;
};

EXTERN_C const IID IID_IGraphConfig;

MIDL_INTERFACE("03A1EB8E-32BF-4245-8502-114D08A9CB88")
IGraphConfig : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Reconnect(
        IPin *pOutputPin,
        IPin *pInputPin,
        const AM_MEDIA_TYPE *pmtFirstConnection,
        IBaseFilter *pUsingFilter,
        HANDLE hAbortEvent,
        DWORD dwFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE Reconfigure(
        IGraphConfigCallback *pCallback,
        PVOID pvContext,
        DWORD dwFlags,
        HANDLE hAbortEvent) = 0;

    virtual HRESULT STDMETHODCALLTYPE AddFilterToCache(
        IBaseFilter *pFilter) = 0;

    virtual HRESULT STDMETHODCALLTYPE EnumCacheFilter(
        IEnumFilters **pEnum) = 0;

    virtual HRESULT STDMETHODCALLTYPE RemoveFilterFromCache(
        IBaseFilter *pFilter) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetStartTime(
        REFERENCE_TIME *prtStart) = 0;

    virtual HRESULT STDMETHODCALLTYPE PushThroughData(
        IPin *pOutputPin,
        IPinConnection *pConnection,
        HANDLE hEventAbort) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetFilterFlags(
        IBaseFilter *pFilter,
        DWORD dwFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetFilterFlags(
        IBaseFilter *pFilter,
        DWORD *pdwFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE RemoveFilterEx(
        IBaseFilter *pFilter,
        DWORD Flags) = 0;
};

/* ---- quality / misc ---- */

EXTERN_C const IID IID_IQualityControl;

MIDL_INTERFACE("56a868a5-0ad4-11ce-b03a-0020af0ba770")
IQualityControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Notify(
        IBaseFilter *pSelf,
        Quality q) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetSink(
        IQualityControl *piqc) = 0;
};

EXTERN_C const IID IID_IAMovieSetup;

MIDL_INTERFACE("a3d8cec0-7e5a-11cf-bbc5-00805f6cef20")
IAMovieSetup : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Register(void) = 0;

    virtual HRESULT STDMETHODCALLTYPE Unregister(void) = 0;
};

typedef IAMovieSetup *PAMOVIESETUP;

EXTERN_C const IID IID_ISeekingPassThru;

MIDL_INTERFACE("36b73883-c2c8-11cf-8b46-00805f6cef60")
ISeekingPassThru : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Init(
        BOOL bSupportRendering,
        IPin *pPin) = 0;
};

EXTERN_C const IID IID_IMediaSeeking;

/* 1999: 17 methods */
MIDL_INTERFACE("36b73880-c2c8-11cf-8b46-00805f6cef60")
IMediaSeeking : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetCapabilities(
        DWORD *pCapabilities) = 0;

    virtual HRESULT STDMETHODCALLTYPE CheckCapabilities(
        DWORD *pCapabilities) = 0;

    virtual HRESULT STDMETHODCALLTYPE IsFormatSupported(
        const GUID *pFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE QueryPreferredFormat(
        GUID *pFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetTimeFormat(
        GUID *pFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE IsUsingTimeFormat(
        const GUID *pFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetTimeFormat(
        const GUID *pFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetDuration(
        LONGLONG *pDuration) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetStopPosition(
        LONGLONG *pStop) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetCurrentPosition(
        LONGLONG *pCurrent) = 0;

    virtual HRESULT STDMETHODCALLTYPE ConvertTimeFormat(
        LONGLONG *pTarget,
        const GUID *pTargetFormat,
        LONGLONG Source,
        const GUID *pSourceFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetPositions(
        LONGLONG *pCurrent,
        DWORD dwCurrentFlags,
        LONGLONG *pStop,
        DWORD dwStopFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetPositions(
        LONGLONG *pCurrent,
        LONGLONG *pStop) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetAvailable(
        LONGLONG *pEarliest,
        LONGLONG *pLatest) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetRate(
        double dRate) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetRate(
        double *pdRate) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetPreroll(
        LONGLONG *pllPreroll) = 0;
};

EXTERN_C const IID IID_IAMStreamControl;

MIDL_INTERFACE("36b73881-c2c8-11cf-8b46-00805f6cef60")
IAMStreamControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE StartAt(
        const REFERENCE_TIME *ptStart,
        DWORD dwCookie) = 0;

    virtual HRESULT STDMETHODCALLTYPE StopAt(
        const REFERENCE_TIME *ptStop,
        BOOL bSendExtra,
        DWORD dwCookie) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetInfo(
        AM_STREAM_INFO *pInfo) = 0;
};

EXTERN_C const IID IID_IAMFilterMiscFlags;

MIDL_INTERFACE("2dd74950-a890-11d1-abe8-00a0c905f375")
IAMFilterMiscFlags : public IUnknown
{
public:
    virtual ULONG STDMETHODCALLTYPE GetMiscFlags(void) = 0;
};

/* ---- filter mapper ---- */

EXTERN_C const IID IID_IFilterMapper;

MIDL_INTERFACE("56a868a3-0ad4-11ce-b03a-0020af0ba770")
IFilterMapper : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE RegisterFilter(
        CLSID clsid,
        LPCWSTR Name,
        DWORD dwMerit) = 0;

    virtual HRESULT STDMETHODCALLTYPE RegisterFilterInstance(
        CLSID clsid,
        LPCWSTR Name,
        CLSID *MRId) = 0;

    virtual HRESULT STDMETHODCALLTYPE RegisterPin(
        CLSID Filter,
        LPCWSTR Name,
        BOOL bRendered,
        BOOL bOutput,
        BOOL bZero,
        BOOL bMany,
        CLSID ConnectsToFilter,
        LPCWSTR ConnectsToPin) = 0;

    virtual HRESULT STDMETHODCALLTYPE RegisterPinType(
        CLSID clsFilter,
        LPCWSTR strName,
        CLSID clsMajorType,
        CLSID clsSubType) = 0;

    virtual HRESULT STDMETHODCALLTYPE UnregisterFilter(
        CLSID Filter) = 0;

    virtual HRESULT STDMETHODCALLTYPE UnregisterFilterInstance(
        CLSID MRId) = 0;

    virtual HRESULT STDMETHODCALLTYPE UnregisterPin(
        CLSID Filter,
        LPCWSTR Name) = 0;

    virtual HRESULT STDMETHODCALLTYPE EnumMatchingFilters(
        IEnumRegFilters **ppEnum,
        DWORD dwMerit,
        BOOL bInputNeeded,
        CLSID clsInMaj,
        CLSID clsInSub,
        BOOL bRender,
        BOOL bOututNeeded,
        CLSID clsOutMaj,
        CLSID clsOutSub) = 0;
};

EXTERN_C const IID IID_IFilterMapper2;

MIDL_INTERFACE("b79bb0b0-33c1-11d1-abe1-00a0c905f375")
IFilterMapper2 : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE CreateCategory(
        REFCLSID clsidCategory,
        DWORD dwCategoryMerit,
        LPCWSTR Description) = 0;

    virtual HRESULT STDMETHODCALLTYPE UnregisterFilter(
        const CLSID *pclsidCategory,
        LPCOLESTR szInstance,
        REFCLSID Filter) = 0;

    virtual HRESULT STDMETHODCALLTYPE RegisterFilter(
        REFCLSID clsidFilter,
        LPCWSTR Name,
        IMoniker **ppMoniker,
        const CLSID *pclsidCategory,
        LPCOLESTR szInstance,
        const REGFILTER2 *prf2) = 0;

    virtual HRESULT STDMETHODCALLTYPE EnumMatchingFilters(
        IEnumMoniker **ppEnum,
        DWORD dwFlags,
        BOOL bExactMatch,
        DWORD dwMerit,
        BOOL bInputNeeded,
        DWORD cInputTypes,
        const GUID *pInputTypes,
        const REGPINMEDIUM *pMedIn,
        const CLSID *pPinCategoryIn,
        BOOL bRender,
        BOOL bOutputNeeded,
        DWORD cOutputTypes,
        const GUID *pOutputTypes,
        const REGPINMEDIUM *pMedOut,
        const CLSID *pPinCategoryOut) = 0;
};

/* ---- KS property set (DirectShow form: Set/Get/QuerySupported) ---- */

EXTERN_C const IID IID_IKsPropertySet;

MIDL_INTERFACE("31EFAC30-515C-11d0-A9AA-00AA0061BE93")
IKsPropertySet : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE Set(
        REFGUID guidPropSet,
        DWORD dwPropID,
        LPVOID pInstanceData,
        DWORD cbInstanceData,
        LPVOID pPropData,
        DWORD cbPropData) = 0;

    virtual HRESULT STDMETHODCALLTYPE Get(
        REFGUID guidPropSet,
        DWORD dwPropID,
        LPVOID pInstanceData,
        DWORD cbInstanceData,
        LPVOID pPropData,
        DWORD cbPropData,
        DWORD *pcbReturned) = 0;

    virtual HRESULT STDMETHODCALLTYPE QuerySupported(
        REFGUID guidPropSet,
        DWORD dwPropID,
        DWORD *pTypeSupport) = 0;
};

EXTERN_C const IID IID_IAMStreamConfig;

/* 1999: 4 methods */
MIDL_INTERFACE("C6E13340-30AC-11d0-A18C-00A0C9118956")
IAMStreamConfig : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetFormat(
        AM_MEDIA_TYPE *pmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetFormat(
        AM_MEDIA_TYPE **ppmt) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetNumberOfCapabilities(
        int *piCount,
        int *piSize) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetStreamCaps(
        int iIndex,
        AM_MEDIA_TYPE **ppmt,
        BYTE *pSCC) = 0;
};

EXTERN_C const IID IID_IAMVideoControl;

/* 1999: 6 methods */
MIDL_INTERFACE("6a2e0670-28e4-11d0-a18c-00a0c9118956")
IAMVideoControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetCaps(
        IPin *pPin,
        long *pCapsFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetMode(
        IPin *pPin,
        long Mode) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetMode(
        IPin *pPin,
        long *Mode) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetCurrentActualFrameRate(
        IPin *pPin,
        LONGLONG *ActualFrameRate) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetMaxAvailableFrameRate(
        IPin *pPin,
        long iIndex,
        SIZE Dimensions,
        LONGLONG *MaxAvailableFrameRate) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetFrameRateList(
        IPin *pPin,
        long iIndex,
        SIZE Dimensions,
        long *ListSize,
        LONGLONG **FrameRates) = 0;
};

/* Classic camera adjustments (brightness / contrast / saturation /
   sharpness / white balance / ...). 3 methods; the layout is identical
   in the 26100 strmif.h (single stable GUID across eras). The 26100 SDK
   no longer ships this interface at all, so it is declared here; the IID
   resolves from strmiids.lib at link time. */
EXTERN_C const IID IID_IAMCameraControl;

MIDL_INTERFACE("C6E13370-30AC-11d0-A18C-00A0C9118956")
IAMCameraControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetRange(
        long Property,
        long *pMin,
        long *pMax,
        long *pSteppingDelta,
        long *pDefault,
        long *pCapsFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE Set(
        long Property,
        long lValue,
        long Flags) = 0;

    virtual HRESULT STDMETHODCALLTYPE Get(
        long Property,
        long *lValue,
        long *Flags) = 0;
};

/* Standard video-processor adjustments (brightness / contrast / hue /
   saturation / sharpness / gamma / colour enable / white balance /
   backlight / gain). 3 methods; identical vtable layout to the
   IAMCameraControl declaration above. Enum values and flags are the
   SDK's (strmif.h tagVideoProcAmpProperty / tagVideoProcAmpFlags);
   the reduced 1995-era SDK header used by this build does not ship
   them, so they are declared here. The IID resolves from strmiids.lib
   at link time (same convention as IAMCameraControl above). */

typedef enum tagVideoProcAmpProperty {
    VideoProcAmp_Brightness            = 0,
    VideoProcAmp_Contrast              = 1,
    VideoProcAmp_Hue                   = 2,
    VideoProcAmp_Saturation            = 3,
    VideoProcAmp_Sharpness             = 4,
    VideoProcAmp_Gamma                 = 5,
    VideoProcAmp_ColorEnable           = 6,
    VideoProcAmp_WhiteBalance          = 7,
    VideoProcAmp_BacklightCompensation = 8,
    VideoProcAmp_Gain                  = 9
} VideoProcAmpProperty;

typedef enum tagVideoProcAmpFlags {
    VideoProcAmp_Flags_Auto    = 0x1,
    VideoProcAmp_Flags_Manual  = 0x2
} VideoProcAmpFlags;

EXTERN_C const IID IID_IAMVideoProcAmp;

MIDL_INTERFACE("C6E13360-30AC-11d0-A18C-00A0C9118956")
IAMVideoProcAmp : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetRange(
        long Property,
        long *pMin,
        long *pMax,
        long *pSteppingDelta,
        long *pDefault,
        long *pCapsFlags) = 0;

    virtual HRESULT STDMETHODCALLTYPE Set(
        long Property,
        long lValue,
        long Flags) = 0;

    virtual HRESULT STDMETHODCALLTYPE Get(
        long Property,
        long *lValue,
        long *Flags) = 0;
};

#else /* C usage */
#error "ds99.h: C usage is not supported (C++ only)"
#endif /* __cplusplus && !CINTERFACE */

/* ========================================================================
 * Core DirectShow CLSIDs
 *
 * Values are the canonical ones (matching the dssysreg.exe registration).
 * CLSID_SystemDeviceEnum / CLSID_VideoInputDeviceCategory are provided by
 * the SDK's shared\uuids.h and intentionally not redefined here.
 * ======================================================================== */

#ifdef __cplusplus
extern "C" {
#endif

/* {56A86893-DED8-4C95-83EB-07607B37C736} Filter Graph Manager (qmgr.dll)
 * Symbol name is lowercase "g" to match the strmiids.lib export
 * (CLSID_FilgraphManager); C symbol names are case-sensitive. */
DEFINE_GUID(CLSID_FilgraphManager,
    0x56a86893, 0xded8, 0x4c95, 0x83, 0xeb, 0x07, 0x60, 0x7b, 0x37, 0xc7, 0x36);

/* {58A11CF4-9A3B-11D1-893C-0000F804622C} Null Renderer (1999 name/value;
 * NOT registered on this system - use CLSID_NullRenderer below). */
DEFINE_GUID(CLSID_NULL,
    0x58a11cf4, 0x9a3b, 0x11d1, 0x89, 0x3c, 0x00, 0x00, 0xf8, 0x04, 0x62, 0x2c);

/* {C1F400A4-3F08-11D3-9F0B-006008039E37} Null Renderer (quartz.dll).
 * Modern Windows CLSID, verified 2026-11-23 in the registry after
 * regsvr32 quartz.dll. */
DEFINE_GUID(CLSID_NullRenderer,
    0xc1f400a4, 0x3f08, 0x11d3, 0x9f, 0x0b, 0x00, 0x60, 0x08, 0x03, 0x9e, 0x37);

/* Video Renderer (quartz.dll). Modern Windows CLSID, verified 2026-11-23
 * in the registry after regsvr32 quartz.dll; the 1999-era
 * 32853FC4-2E11-11D0-9C04-00A0C903F301 is not registered here. */
DEFINE_GUID(CLSID_VideoRenderer,
    0x70e102b0, 0x5556, 0x11ce, 0x97, 0xc0, 0x00, 0xaa, 0x00, 0x55, 0x59, 0x5a);

/* Audio Renderer (quartz.dll). Modern Windows CLSID, verified 2026-11-23
 * in the registry after regsvr32 quartz.dll; the 1999-era
 * CA0CF2BB-AD3C-11D0-93E3-00A0C903F301 is not registered here. */
DEFINE_GUID(CLSID_AudioRenderer,
    0xe30629d1, 0x27e5, 0x11ce, 0x87, 0x5d, 0x00, 0x60, 0x8c, 0xb7, 0x80, 0x66);

/* Memory Allocator (quartz.dll). Modern Windows CLSID, verified 2026-11-23
 * in the registry after regsvr32 quartz.dll; the 1999-era
 * 55573A80-DE82-11CE-8005-000000000044 is not registered here. */
DEFINE_GUID(CLSID_MemoryAllocator,
    0x1e651cc0, 0xb199, 0x11d0, 0x82, 0x12, 0x00, 0xc0, 0x4f, 0xc3, 0x2c, 0x45);

/* {56A868A4-0AD4-11CE-B03A-0020AF0BA770} Filter Mapper (quartz.dll) */
DEFINE_GUID(CLSID_FilterMapper,
    0x56a868a4, 0x0ad4, 0x11ce, 0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70);

/* {742584A3-A56F-4F81-9E24-4BF2B23C2D42} Filter Mapper 2 (quartz.dll) */
DEFINE_GUID(CLSID_FilterMapper2,
    0x742584a3, 0xa56f, 0x4f81, 0x9e, 0x24, 0x4b, 0xf2, 0xb2, 0x3c, 0x2d, 0x42);

/* {56A868B4-0AD4-11CE-B03A-0020AF0BA770} Seeking Pass Thru (quartz.dll) */
DEFINE_GUID(CLSID_SeekingPassThru,
    0x56a868b4, 0x0ad4, 0x11ce, 0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70);

#ifdef __cplusplus
}
#endif

#endif /* __DS99__ */
