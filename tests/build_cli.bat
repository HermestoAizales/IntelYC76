@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1
cl /EHsc /nologo /MD /O2 /I..\include /I..\libusb\include ..\src\main.c ..\src\yc76_usb.c ..\src\yc76_stream.c ..\src\yc76_video.c /link /LIBPATH:..\libusb\lib libusb-1.0.lib kernel32.lib user32.lib ws2_32.lib /OUT:..\build\yc76ctl.exe
