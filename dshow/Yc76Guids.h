/**
 * Yc76Guids.h - GUID definitions for DirectShow Source Filter
 *
 * Defines the COM GUIDs for the YC76 Source Filter.
 * These are unique — generated for this project.
 *
 * Generate your own with: uuidgen (Linux) or guidgen (Visual Studio)
 */

#ifndef YC76GUIDS_H
#define YC76GUIDS_H

/* {E35D8B60-1B4C-4E8A-9B2F-7C3A1D5E6F8A} */
DEFINE_GUID(CLSID_Yc76SourceFilter,
    0xe35d8b60, 0x1b4c, 0x4e8a, 0x9b, 0x2f, 0x7c, 0x3a, 0x1d, 0x5e, 0x6f, 0x8a);

/* {F47D9C71-2C5D-5F9B-AC3F-8D4B2E6F7A9B} */
DEFINE_GUID(CLSID_Yc76Pin,
    0xf47d9c71, 0x2c5d, 0x5f9b, 0xac, 0x3f, 0x8d, 0x4b, 0x2e, 0x6f, 0x7a, 0x9b);

/* Standard DirectShow category GUIDs (Microsoft) */
/* {83921972-832A-11D2-A3E9-00A0C9223196} - Media Source */
DEFINE_GUID(CATID_MediaSource,
    0x83921972, 0x832a, 0x11d2, 0xa3, 0xe9, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96);

/* {860BB310-5D01-11D0-BD3B-00A0C911CE86} - Video Input Device
 * (CLSID_VideoInputDeviceCategory in the Windows SDK uuids.h, "Video
 * capture category"; the category VLC and the System Device Enumerator
 * use for CreateClassEnumerator on capture devices) */
DEFINE_GUID(CATID_VideoInputDevice,
    0x860bb310, 0x5d01, 0x11d0, 0xbd, 0x3b, 0x00, 0xa0, 0xc9, 0x11, 0xce, 0x86);

/* Legacy-generation DirectShow IIDs. The 2026 System32 quartz graph
 * manager probes source filters at AddFilter time with the 1996-era
 * (11CF) IAMFilterMiscFlags ID and the KS IKsPropertySet ID in
 * addition to the modern SDK IIDs (live trace 2026-11-25). The vtable
 * layouts are identical to the modern counterparts, so the filter
 * answers both generations with its real faces. */
/* {8E1C39A1-DE53-11CF-AA63-0080C744528D} - IAMFilterMiscFlags (1996) */
DEFINE_GUID(IID_IAMFilterMiscFlags_1996,
    0x8e1c39a1, 0xde53, 0x11cf, 0xaa, 0x63, 0x00, 0x80, 0xc7, 0x44, 0x52, 0x8d);

/* {F90A6130-B658-11D2-AE49-0000F8754B99} - IKsPropertySet (KS, ks.h) */
DEFINE_GUID(IID_IKsPropertySet_KS,
    0xf90a6130, 0xb658, 0x11d2, 0xae, 0x49, 0x00, 0x00, 0xf8, 0x75, 0x4b, 0x99);

/* Classic-generation DirectShow CAPTURE IIDs (1996/1999 SDKs).
 *
 * The 2026 SDK (10.0.26100) reassigned these GUIDs to unrelated
 * interfaces:
 *   31EFAC30-...  26100: IKsPropertySet      (um\dsound.h)
 *   F185FE76-...  26100: IAMPushSource       (um\strmif.h)
 *   36B73880-...  2026: IMediaSeeking       (um\strmif.h)
 *   37D84F60-...  26100: IPersistPropertyBag (um\ocidl.h)
 *   2DD74950-...  26100: IAMFilterMiscFlags  (um\strmif.h)
 *
 * Third-party players (VLC, MPC-BE) are built against the classic SDK
 * and QI capture filters/pins with these classic IDs. Proven by the
 * live QI trace of 2026-11-25: MPC-BE gave up with "no capture pin"
 * after the 1999 IAMStreamConfig QI returned E_NOINTERFACE, and VLC
 * ran the graph without a format list and displayed nothing.
 *
 * How the pin answers each (all proven by the live QI traces of
 * 2026-11-25):
 *  - 31EFAC30: 1999-layout IAMStreamConfig face (classic players need
 *    it; MPC-BE gave up with "no capture pin" after E_NOINTERFACE).
 *    Because 2026 quartz QIs the same GUID as IKsPropertySet, that
 *    face's Set/Get/QuerySupported slots dispatch on argument shape
 *    and turn 2026 KS calls into a safe E_PROP_SET_UNSUPPORTED no-op.
 *    (A plain face here lets 2026 quartz drive the slots as
 *    IKsPropertySet::Set(REFGUID,ULONG,...) -> SetFormat(&PropSet),
 *    i.e. dereference the GUID bytes as an AM_MEDIA_TYPE: observed
 *    AV 2026-11-25.)
 *  - 6A2E0670 (2026 IAMVideoControl): real face.
 *  - 36B73880 / F185FE76: honest E_NOINTERFACE - the 2026 quartz
 *    render pipeline QIs pins with these for IMediaSeeking /
 *    IAMPushSource; answering them with the IAMVideoControl face
 *    let a 2026 caller drive foreign vtable slots (observed AV:
 *    IMediaSeeking::GetAvailable -> GetCameraControl). Classic
 *    players lose IAMVideoControl (VLC streamed fine without it;
 *    MPC-BE never probed for it). Kept for documentation. */
/* {31EFAC30-515C-11D0-A9AA-00AA0061BE93} - IAMStreamConfig (1999) */
DEFINE_GUID(IID_IAMStreamConfig_1999,
    0x31efac30, 0x515c, 0x11d0, 0xa9, 0xaa, 0x00, 0xaa, 0x00, 0x61, 0xbe, 0x93);
/* {F185FE76-E64E-11D2-B76E-00C04FB6BD3D} - IAMVideoControl (1999) */
DEFINE_GUID(IID_IAMVideoControl_1999,
    0xf185fe76, 0xe64e, 0x11d2, 0xb7, 0x6e, 0x00, 0xc0, 0x4f, 0xb6, 0xbd, 0x3d);
/* {36B73880-C2C8-11CF-8B46-00805F6CEF60} - IAMVideoControl (1996) */
DEFINE_GUID(IID_IAMVideoControl_1996,
    0x36b73880, 0xc2c8, 0x11cf, 0x8b, 0x46, 0x00, 0x80, 0x5f, 0x6c, 0xef, 0x60);
/* {C6E13370-30AC-11D0-A18C-00A0C9118956} - IAMCameraControl (classic)
 * SUPERSEDED 2026-12-10: the filter no longer answers this face. It mapped
 * brightness/contrast/... onto the classic CameraControl property numbers
 * (Pan/Tilt/Zoom/...) - non-standard, and no player ever surfaced it. The
 * standard camera-adjustment interface is now IAMVideoProcAmp
 * (C6E13360-30AC-11D0-A18C-00A0C9118956), matched with inline literals in
 * Yc76Filter.cpp (same /GL rationale as below). Definition kept as the
 * canonical documented value.
 *
 * The classic camera-adjustment interface (brightness/contrast/saturation/
 * sharpness/white balance). The GUID is stable across all SDK eras (the
 * 26100 SDK still declares exactly this one in um\strmif.h), so - unlike
 * the capture IIDs above - there is no dual-generation split.
 *
 * Named IID_IAMCameraControl_YC76 (project suffix, like the other
 * cross-era IIDs above) to keep it out of any strmiids.lib name
 * collision. NOTE 2026-11-25: the suffix alone did NOT fix the QI -
 * the /GL (LTCG) linker re-assigns this COMDAT's .rdata slot to a
 * function-pointer table, so a compiled `riid == IID_...` comparison
 * reads garbage (probe and filter logged byte-identical GUIDs, yet
 * QI returned E_NOINTERFACE). The QI code therefore matches this GUID
 * via Yc76IsIID() with literal fields (see Yc76Filter.cpp); this
 * definition is kept as the canonical documented value. */
DEFINE_GUID(IID_IAMCameraControl_YC76,
    0xc6e13370, 0x30ac, 0x11d0, 0xa1, 0x8c, 0x00, 0xa0, 0xc9, 0x11, 0x89, 0x56);
/* {37D84F60-42CB-11CE-8135-00AA004BB851} - IAMVideoDevice (classic)
 * (not defined anywhere in the 26100 SDK; declared locally.
 * Post-mortem 2026-11-25: both VLC and MPC-BE QI the filter with the
 * in-memory byte sequence
 *   60 4f d8 37 cb 42 ce 11 81 35 00 aa 00 4b b8 51
 * which is Data1=0x37d84f60, Data2=0x42cb, Data3=0x11ce. The 16-bit
 * words are stored LITTLE-ENDIAN, so the raw bytes "cb 42" / "ce 11"
 * ARE 0x42cb / 0x11ce. A previous revision misread the raw bytes as
 * the text form and "fixed" this to 0xcb42/0xce11, which broke the
 * match again (every session died right after this QI with
 * E_NOINTERFACE). The classic SDK definition is 0x37d84f60, 0x42cb,
 * 0x11ce - do NOT swap it.) */
DEFINE_GUID(IID_IAMVideoDevice,
    0x37d84f60, 0x42cb, 0x11ce, 0x81, 0x35, 0x00, 0xaa, 0x00, 0x4b, 0xb8, 0x51);

/* Standard DirectShow GUIDs (from Windows SDK) */
/* {73646976-0000-0010-8000-00AA00389B71} - MEDIATYPE_Video */
/* {32595559-0000-0010-8000-00AA00389B71} - MEDIASUBTYPE_YUY2 */
/* {32315659-0000-0010-8000-00AA00389B71} - MEDIASUBTYPE_YV12 */
/* {00000000-0000-0000-0000-000000000000} - GUID_NULL */

/* Pin name */
#define YC76_PIN_NAME       L"Video Output"

#endif /* YC76GUIDS_H */
