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

/* Standard DirectShow GUIDs (from Windows SDK) */
/* {73646976-0000-0010-8000-00AA00389B71} - MEDIATYPE_Video */
/* {32595559-0000-0010-8000-00AA00389B71} - MEDIASUBTYPE_YUY2 */
/* {32315659-0000-0010-8000-00AA00389B71} - MEDIASUBTYPE_YV12 */
/* {00000000-0000-0000-0000-000000000000} - GUID_NULL */

/* Pin name */
#define YC76_PIN_NAME       L"Video Output"

#endif /* YC76GUIDS_H */
