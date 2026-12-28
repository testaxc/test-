@echo off
cd /d "%~dp0"
where geode >nul 2>&1
if errorlevel 1 (
    echo Geode CLI is not installed. See README.md for setup.
    pause
    exit /b 1
)
if not defined GEODE_SDK (
    echo GEODE_SDK is not configured. Install the matching SDK and reopen this window.
    pause
    exit /b 1
)
geode build
if errorlevel 1 (
    echo Build failed. Copy the compiler error for troubleshooting.
    pause
    exit /b 1
)
echo Build finished. Look for ccoil.dashlearner.geode inside build.
pause
