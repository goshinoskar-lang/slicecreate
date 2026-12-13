@echo off
REM Builds SliceCrate (VST3 + standalone) on Windows and installs the VST3 where Ableton looks.
REM Needs: Visual Studio 2022 or "Build Tools for Visual Studio 2022" with the
REM "Desktop development with C++" workload (it includes CMake), plus Git.
setlocal
cd /d "%~dp0"

where cmake >nul 2>nul
if errorlevel 1 (
  for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VSDIR=%%i"
  if defined VSDIR set "PATH=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
)
where cmake >nul 2>nul
if errorlevel 1 (
  echo CMake not found. Install Visual Studio 2022 Build Tools with "Desktop development with C++".
  exit /b 1
)

cmake -B build -G "Visual Studio 17 2022" -A x64 || exit /b 1
cmake --build build --config Release --parallel || exit /b 1

set "SRC=%CD%\build\SliceCrate_artefacts\Release\VST3\SliceCrate.vst3"
set "DST=%CommonProgramFiles%\VST3\SliceCrate.vst3"
echo.
echo Installing VST3 to "%DST%" ...
xcopy "%SRC%" "%DST%\" /E /I /Y /Q >nul 2>nul
if errorlevel 1 (
  echo That folder needs admin rights - approve the Windows prompt to copy it.
  powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile','-Command','Copy-Item -Recurse -Force ''%SRC%'' ''%CommonProgramFiles%\VST3\'''"
)
if exist "%DST%" (echo Installed. In Ableton: Options ^> Preferences ^> Plug-Ins, turn on "Use VST3 Plug-in System Folders", then Rescan.) else (echo Copy failed - copy "%SRC%" into "%CommonProgramFiles%\VST3" yourself.)
echo Standalone app: build\SliceCrate_artefacts\Release\Standalone\SliceCrate.exe
endlocal
