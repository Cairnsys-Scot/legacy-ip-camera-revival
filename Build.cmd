@echo off
setlocal
pushd "%~dp0" || exit /b 1
echo Building both cameras. For prerequisites see docs\BUILD.md.
where py >nul 2>nul
if errorlevel 1 (
    python build.py
) else (
    py -3.12 build.py
)
set "rc=%errorlevel%"
if not "%rc%"=="0" echo Build failed. See docs\BUILD.md for setup and troubleshooting.
popd
pause
exit /b %rc%
