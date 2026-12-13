@echo off
REM Double-click to install SliceCrate for Ableton. Windows will ask for admin permission.
cd /d "%~dp0"
net session >nul 2>nul
if errorlevel 1 (
  powershell -NoProfile -Command "Start-Process '%~f0' -Verb RunAs"
  exit /b
)
xcopy "%~dp0SliceCrate.vst3" "%CommonProgramFiles%\VST3\SliceCrate.vst3\" /E /I /Y /Q
if errorlevel 1 (echo Install failed. & pause & exit /b 1)
echo.
echo SliceCrate installed to %CommonProgramFiles%\VST3
echo In Ableton: Options ^> Preferences ^> Plug-Ins, turn on "Use VST3 Plug-in System Folders", then click Rescan.
echo SliceCrate shows up under Plug-Ins in the browser.
echo.
echo Optional: double-click setup-stems-windows.bat once to enable SPLIT STEMS.
pause
