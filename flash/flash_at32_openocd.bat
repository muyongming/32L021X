@echo off
rem Flash AT32L021 using the bundled Artery-enabled OpenOCD (supports at32l021xx flash driver).
rem IMPORTANT: Run as Administrator (right-click -> Run as administrator).
setlocal EnableExtensions DisableDelayedExpansion

rem ---- colour ---------------------------------------------------------------
rem Green = flashed, red = failed, done with cmd's own `color` command (0A / 0C)
rem so plain cmd.exe shows it too - no ANSI escapes involved.  Switches are the
rem same as flash.bat: FLASH_COLOR=auto|always|never and NO_COLOR=1.  This
rem script has no option parser, so the environment variable is the only knob.
set "COLOR_MODE=%FLASH_COLOR%"
if not defined COLOR_MODE set "COLOR_MODE=auto"
set "C_ON=0"
if /i "%COLOR_MODE%"=="auto" set "C_ON=1"
if /i "%COLOR_MODE%"=="always" set "C_ON=1"
if /i "%COLOR_MODE%"=="never" set "C_ON=0"
if /i "%COLOR_MODE%"=="always" goto colors_ready
if defined NO_COLOR set "C_ON=0"
if /i "%TERM%"=="dumb" set "C_ON=0"
:colors_ready
set "C_OK=0A"
set "C_ERR=0C"
set "C_RST=07"

set "ROOT=%~dp0.."
set "OC=%ROOT%\tools\artery-openocd\bin-windows_amd64\openocd.exe"
set "SCRIPTS=%ROOT%\tools\artery-openocd\scripts"
set "IMAGE=%ROOT%\build\firmware.elf"
set "SPEED=400"

if "%C_ON%"=="1" color %C_RST%

if not exist "%OC%" (
    if "%C_ON%"=="1" color %C_ERR%
    echo error: bundled OpenOCD not found: %OC%
    exit /b 2
)
if not exist "%IMAGE%" (
    if "%C_ON%"=="1" color %C_ERR%
    echo error: firmware not found: %IMAGE%
    echo run build.sh first.
    exit /b 2
)

set "IMG_TCL=%IMAGE:\=/%"
set "UNIFIED_CFG=%~dp0at32l021.cfg"
echo ==^> Flashing %IMAGE% via ST-Link ^(SWD^), speed %SPEED% kHz ...
echo NOTE: this script flashes AND starts the app from the reset vector so the debug console works.
"%OC%" -s "%SCRIPTS%" -f "%SCRIPTS%\interface\stlink.cfg" -c "transport select hla_swd" -c "adapter speed %SPEED%" -c "set image_path %IMG_TCL%" -f "%UNIFIED_CFG%"
set "RC=%ERRORLEVEL%"
if "%RC%"=="0" (
    if "%C_ON%"=="1" color %C_OK%
    echo   ok flash done - firmware written and verified
) else (
    if "%C_ON%"=="1" color %C_ERR%
    echo error: flash FAILED ^(OpenOCD exit code %RC%^)
)
exit /b %RC%
