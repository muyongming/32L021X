@echo off
rem Flash AT32L021 using the bundled Artery-enabled OpenOCD (supports at32l021xx flash driver).
rem IMPORTANT: Run as Administrator (right-click -> Run as administrator).
setlocal EnableExtensions DisableDelayedExpansion

set "ROOT=%~dp0.."
set "OC=%ROOT%\tools\artery-openocd\bin-windows_amd64\openocd.exe"
set "SCRIPTS=%ROOT%\tools\artery-openocd\scripts"
set "IMAGE=%ROOT%\build\firmware.elf"
set "SPEED=400"

if not exist "%OC%" (
    echo error: bundled OpenOCD not found: %OC%
    exit /b 2
)
if not exist "%IMAGE%" (
    echo error: firmware not found: %IMAGE%
    echo run build.sh first.
    exit /b 2
)

set "IMG_TCL=%IMAGE:\=/%"
set "UNIFIED_CFG=%~dp0at32l021.cfg"
echo Flashing %IMAGE% via ST-Link ^(SWD^), speed %SPEED% kHz ...
echo NOTE: this script flashes AND starts the app from the reset vector so the debug console works.
"%OC%" -s "%SCRIPTS%" -f "%SCRIPTS%\interface\stlink.cfg" -c "transport select hla_swd" -c "adapter speed %SPEED%" -c "set image_path %IMG_TCL%" -f "%UNIFIED_CFG%"
exit /b %ERRORLEVEL%
