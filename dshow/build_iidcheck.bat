@echo off
rem One-off diagnostic build: same include chain as the filter (SDK 26100).
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64 10.0.26100.0 >nul
cd /d "%~dp0"
cl /nologo /O2 /MD /EHsc /W3 /DNDEBUG /D_WINDOWS /D_USRDLL ^
  /I"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um" ^
  /I..\include /I..\dshow /I..\libusb\include /I..\baseclasses ^
  iidcheck.cpp ^
  /link /SUBSYSTEM:CONSOLE strmiids.lib
exit /b %ERRORLEVEL%
