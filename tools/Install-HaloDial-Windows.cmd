@echo off
title HaloDial Companion Installer (Windows)
echo ===================================================
echo   HaloDial Companion Installer (Optional)
echo ===================================================
echo.
echo Your HaloDial clock, weather, WiZ lights, and USB
echo media/volume keys already work without this app.
echo.
echo This installer adds:
echo   - Live song title and artist on the Media screen
echo   - Exact Windows volume %% and mute sync
echo   - Automatic silent start on Windows login
echo.
echo Source: https://github.com/debashish2584/halodial
echo.
set /p CONSENT="Download and install HaloDial Media Bridge? (Y/N): "
if /I not "%CONSENT%"=="Y" (
  echo Cancelled. No changes were made.
  pause
  exit /b 0
)

set "DIR=%LOCALAPPDATA%\HaloDial"
if not exist "%DIR%" mkdir "%DIR%"

where python >nul 2>&1
if errorlevel 1 (
  echo.
  echo Python 3 was not found. Please install Python 3 from https://www.python.org/downloads/
  echo (check "Add Python to PATH"), then run this installer again.
  pause
  exit /b 1
)

echo.
echo [1/3] Downloading halodial_media_bridge.py from GitHub...
powershell -NoProfile -Command "Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/debashish2584/halodial/main/tools/halodial_media_bridge.py' -OutFile '%DIR%\halodial_media_bridge.py'"
if errorlevel 1 (
  echo Download failed. Check your internet connection and retry.
  pause
  exit /b 1
)

echo [2/3] Installing Python dependencies (pyserial, pycaw, comtypes)...
python -m pip install --user --quiet pyserial pycaw comtypes

echo [3/3] Setting up silent auto-start on login...
set "STARTUP=%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\HaloDial-Bridge.vbs"
(
  echo Set sh = CreateObject("WScript.Shell"^)
  echo sh.Run "pythonw ""%DIR%\halodial_media_bridge.py""", 0, False
) > "%STARTUP%"

powershell -NoProfile -Command "Get-CimInstance Win32_Process | Where-Object { $_.Name -like 'python*' -and $_.CommandLine -like '*halodial_media_bridge.py*' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }" >nul 2>&1
start "" pythonw "%DIR%\halodial_media_bridge.py"
echo.
echo Done! HaloDial Media Bridge is now running and will start on every login.
echo To uninstall, delete: %STARTUP% and %DIR%
pause
