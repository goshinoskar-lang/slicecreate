@echo off
REM One-time setup for SliceCrate's stem splitter (Demucs).
REM Creates a private Python environment in %APPDATA%\SliceCrate\demucs-venv.
REM Needs Python 3.10, 3.11 or 3.12 (python.org installer, "py" launcher). Download is ~1-3 GB.
setlocal
set "VENV=%APPDATA%\SliceCrate\demucs-venv"

set "PY="
for %%v in (3.12 3.11 3.10) do (
  if not defined PY (
    py -%%v -c "import sys" >nul 2>nul && set "PY=py -%%v"
  )
)
if not defined PY (
  echo Python 3.10-3.12 not found. Install Python 3.12 from https://www.python.org/downloads/windows/
  echo ^(tick "Add python.exe to PATH" and keep the "py launcher" option^), then run this again.
  exit /b 1
)
echo Using %PY%
if not exist "%VENV%\Scripts\python.exe" %PY% -m venv "%VENV%" || exit /b 1
"%VENV%\Scripts\python.exe" -m pip install --upgrade pip

REM NVIDIA GPU? Use CUDA PyTorch (much faster). Otherwise CPU.
nvidia-smi >nul 2>nul
if errorlevel 1 (
  echo No NVIDIA GPU found - installing CPU PyTorch. Splitting takes a minute or two per song.
  "%VENV%\Scripts\python.exe" -m pip install torch==2.5.1 torchaudio==2.5.1 --index-url https://download.pytorch.org/whl/cpu || exit /b 1
) else (
  echo NVIDIA GPU found - installing CUDA PyTorch.
  "%VENV%\Scripts\python.exe" -m pip install torch==2.5.1 torchaudio==2.5.1 --index-url https://download.pytorch.org/whl/cu121 || exit /b 1
)
"%VENV%\Scripts\python.exe" -m pip install demucs==4.0.1 soundfile || exit /b 1

echo.
echo Testing Demucs...
"%VENV%\Scripts\python.exe" -m demucs --help >nul || exit /b 1
echo Stem splitter ready. In SliceCrate, load a record and click SPLIT STEMS.
endlocal
