@echo off
rem Rebuild the YC76 DirectShow filter DLL (clean, ABI-safe).
rem Usage: build_dll.bat [Rebuild|Build]
setlocal
set TARGET=%1
if "%TARGET%"=="" set TARGET=Rebuild
"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" ^
  "%~dp0yc76filter.sln" /t:%TARGET% /p:Configuration=Release /p:Platform=x64 /m /nologo /clp:ErrorsOnly;Summary
exit /b %ERRORLEVEL%
