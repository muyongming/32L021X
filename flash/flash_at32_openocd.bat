@echo off
rem Flash AT32L021 using the bundled Artery-enabled OpenOCD (supports at32l021xx flash driver).
rem IMPORTANT: Run as Administrator (right-click -> Run as administrator).
setlocal EnableExtensions DisableDelayedExpansion

rem ---- colour ---------------------------------------------------------------
rem Green = flashed, red = failed.  Same switches as flash.bat: FLASH_COLOR=
rem auto|always|never, NO_COLOR=1.  This script has no option parser, so the
rem environment variable is the only switch (a VT-capable console is detected).
set "COLOR_MODE=%FLASH_COLOR%"
if not defined COLOR_MODE set "COLOR_MODE=auto"
set "C_ON=0"
if /i "%COLOR_MODE%"=="always" set "C_ON=1"
if /i "%COLOR_MODE%"=="never" set "C_ON=0"
if /i not "%COLOR_MODE%"=="auto" goto colors_ready
if defined NO_COLOR goto colors_ready
if /i "%TERM%"=="dumb" goto colors_ready
if defined WT_SESSION set "C_ON=1"
if defined ANSICON set "C_ON=1"
if /i "%ConEmuANSI%"=="ON" set "C_ON=1"
if defined TERM_PROGRAM set "C_ON=1"
if /i "%TERM:~0,5%"=="xterm" set "C_ON=1"
:colors_ready
set "C_ERR="
set "C_OK="
set "C_INFO="
set "C_OFF="
if "%C_ON%"=="0" goto colors_done
for /f %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"
set "C_ERR=%ESC%[91m"
set "C_OK=%ESC%[92m"
set "C_INFO=%ESC%[96m"
set "C_OFF=%ESC%[0m"
:colors_done

set "ROOT=%~dp0.."
set "OC=%ROOT%\tools\artery-openocd\bin-windows_amd64\openocd.exe"
set "SCRIPTS=%ROOT%\tools\artery-openocd\scripts"
set "IMAGE=%ROOT%\build\firmware.elf"
set "SPEED=400"

if not exist "%OC%" (
    echo %C_ERR%error:%C_OFF% bundled OpenOCD not found: %OC%
    exit /b 2
)
if not exist "%IMAGE%" (
    echo %C_ERR%error:%C_OFF% firmware not found: %IMAGE%
    echo run build.sh first.
    exit /b 2
)

set "IMG_TCL=%IMAGE:\=/%"
set "UNIFIED_CFG=%~dp0at32l021.cfg"
echo %C_INFO%==^>%C_OFF% Flashing %IMAGE% via ST-Link ^(SWD^), speed %SPEED% kHz ...
echo NOTE: this script flashes AND starts the app from the reset vector so the debug console works.
"%OC%" -s "%SCRIPTS%" -f "%SCRIPTS%\interface\stlink.cfg" -c "transport select hla_swd" -c "adapter speed %SPEED%" -c "set image_path %IMG_TCL%" -f "%UNIFIED_CFG%"
set "RC=%ERRORLEVEL%"
if "%RC%"=="0" (
    echo %C_OK%  ok%C_OFF% flash done - firmware written and verified
) else (
    echo %C_ERR%error:%C_OFF% flash FAILED ^(OpenOCD exit code %RC%^)
)
exit /b %RC%
