@echo off
rem Start the already-flashed AT32L021 application without reprogramming.
rem Use this when the board was power-cycled and is stuck in the ROM bootloader
rem (debug console shows nothing).  Keeps the firmware intact.
rem IMPORTANT: Run as Administrator.
setlocal EnableExtensions DisableDelayedExpansion

set "ROOT=%~dp0.."
set "OC=%ROOT%\tools\artery-openocd\bin-windows_amd64\openocd.exe"
set "SCRIPTS=%ROOT%\tools\artery-openocd\scripts"
set "UNIFIED_CFG=%~dp0at32l021.cfg"
set "SPEED=400"

if not exist "%OC%" (
    echo error: bundled OpenOCD not found: %OC%
    exit /b 2
)

echo Starting the flashed application via ST-Link ^(SWD^), speed %SPEED% kHz ...
echo This loads MSP/PC from the flash vector table and resumes - no flash erase/write.
"%OC%" -s "%SCRIPTS%" -f "%SCRIPTS%\interface\stlink.cfg" -c "transport select hla_swd" -c "adapter speed %SPEED%" -f "%UNIFIED_CFG%"
exit /b %ERRORLEVEL%
