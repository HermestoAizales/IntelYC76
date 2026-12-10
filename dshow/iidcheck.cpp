/* Temporary diagnostic: where does IID_IAMCameraControl LIVE at runtime,
 * and which module provides it? Same include chain as Yc76Filter.cpp. */
#include <windows.h>
#include <stdio.h>
#include <tlhelp32.h>
#include <streams.h>
#include <ds99.h>
#include <initguid.h>
#include <dvdmedia.h>
#include "Yc76Guids.h"

static void printguid(const char *n, const IID &g)
{
    const unsigned char *b = (const unsigned char *)&g;
    printf("%-24s @ %p: ", n, (const void *)&g);
    for (int i = 0; i < 16; i++) printf("%02x ", b[i]);
    printf("\n");
}

static void printmodule(const char *n, const void *p)
{
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
    if (h == INVALID_HANDLE_VALUE) { printf("%s: snapshot failed\n", n); return; }
    MODULEENTRY32 me; me.dwSize = sizeof(me);
    int found = 0;
    printf("%-24s: module = ", n);
    if (Module32First(h, &me)) {
        do {
            if ((const BYTE *)p >= me.modBaseAddr &&
                (const BYTE *)p < (const BYTE *)me.modBaseAddr + me.modBaseSize) {
                printf("%s (base %p size %lu)\n", me.szModule,
                       me.modBaseAddr, me.modBaseSize);
                found = 1;
                break;
            }
        } while (Module32Next(h, &me));
    }
    if (!found) printf("(no module found)\n");
    CloseHandle(h);
}

int main()
{
    printguid("IID_IAMCameraControl", IID_IAMCameraControl);
    printmodule("IID_IAMCameraControl", &IID_IAMCameraControl);
    printguid("IID_IAMVideoDevice", IID_IAMVideoDevice);
    printmodule("IID_IAMVideoDevice", &IID_IAMVideoDevice);
    return 0;
}
