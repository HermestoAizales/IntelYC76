@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "C:\Users\hesa\Documents\New OpenCode Project\IntelYC76\IntelYC76\dshow\fgproxy"
cl.exe /nologo /O2 /W3 /EHsc /c fgproxy.cpp /Fofgproxy.obj || exit /b 1
link.exe /nologo /DLL /OUT:"C:\Users\hesa\Documents\New OpenCode Project\IntelYC76\IntelYC76\dshow\build\Release\fgproxy.dll" fgproxy.obj ole32.lib /EXPORT:DllGetClassObject /EXPORT:DllCanUnloadNow /EXPORT:DllRegisterServer /EXPORT:DllUnregisterServer
