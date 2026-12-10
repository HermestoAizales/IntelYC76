@echo off
rem Build the MPC-BE hang repro harness (hangprobe.exe).
rem Only needs windows.h/objbase.h - GUIDs are defined inline, no strmiids.
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
cd /d "%~dp0"
cl /nologo /O2 /MD /EHsc /W3 /DNDEBUG hangprobe.cpp ^
   /link /SUBSYSTEM:CONSOLE ole32.lib /OUT:hangprobe.exe
exit /b %ERRORLEVEL%
