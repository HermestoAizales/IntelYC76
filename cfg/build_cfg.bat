@echo off
rem Baut das Konfigurations-Tool (WinForms, .NET Framework 4 - kein SDK noetig)
cd /d "%~dp0"
set "CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if not exist "%CSC%" set "CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe"
if not exist "%CSC%" (echo csc.exe nicht gefunden & exit /b 1)
"%CSC%" /nologo /target:winexe /platform:anycpu /out:yc76cfg.exe ^
  /r:System.Windows.Forms.dll /r:System.Drawing.dll Yc76Cfg.cs
if errorlevel 1 exit /b 1
rem libusb-1.0.dll (x64) fuer live lesen/schreiben mitliefern
copy /y "..\dshow\build\Release\libusb-1.0.dll" "libusb-1.0.dll" >nul
echo OK: yc76cfg.exe