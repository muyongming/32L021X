@echo off
rem Flash AT32L021 through DAP-Link (CMSIS-DAP) or ST-Link using the bundled
rem Artery OpenOCD, then start the app from the flash vector table (a plain
rem `reset exit` leaves this chip in its ROM bootloader and the console is
rem silent).  Usage: flash.bat daplink|stlink [--erase] [--image FILE]

setlocal EnableExtensions DisableDelayedExpansion

set "SCRIPT_DIR=%~dp0"
set "ROOT=%SCRIPT_DIR%.."
set "BUNDLED_OC=%ROOT%\tools\artery-openocd\bin-windows_amd64\openocd.exe"
set "BUNDLED_SCRIPTS=%ROOT%\tools\artery-openocd\scripts"
set "UNIFIED_CFG=%SCRIPT_DIR%at32l021.cfg"
set "IMAGE=build\firmware.elf"
set "SPEED=400"
set "ERASE=0"
set "PROFILE=%~1"
set "OC="

if /i "%PROFILE%"=="-h" goto usage
if /i "%PROFILE%"=="--help" goto usage
if /i "%PROFILE%"=="daplink" goto parse
if /i "%PROFILE%"=="stlink" goto parse
goto usage

:parse
shift
if "%~1"=="" goto parsed
if /i "%~1"=="--erase" (
    set "ERASE=1"
    goto parse
)
if /i "%~1"=="--image" (
    if "%~2"=="" (
        echo error: --image needs a file argument
        goto usage
    )
    set "IMAGE=%~2"
    shift
    goto parse
)
echo error: unknown argument: %~1
goto usage

:parsed
rem Lookup order: %OPENOCD% -> bundled -> PATH -> AT32IDE -> usual dirs ->
rem auto-download via flash\get_openocd.py (tools\ is git-ignored, so a fresh
rem clone has no bundled OpenOCD until that runs once).  Set
rem OPENOCD_NO_DOWNLOAD=1 (or OPENOCD_OFFLINE=1) to forbid downloading.
if defined OPENOCD set "OC=%OPENOCD%"
if not defined OC if exist "%BUNDLED_OC%" set "OC=%BUNDLED_OC%"
if not defined OC (
    for /f "delims=" %%i in ('where openocd 2^>nul') do if not defined OC set "OC=%%i"
)
if not defined OC (
    for /f "delims=" %%i in ('where openocd-at32 2^>nul') do if not defined OC set "OC=%%i"
)
if defined AT32IDE_DIR (
    if exist "%AT32IDE_DIR%\OpenOCD\bin\openocd.exe" set "OC=%AT32IDE_DIR%\OpenOCD\bin\openocd.exe"
)
if not defined OC (
    for %%P in (
        "C:\AT32IDE\OpenOCD\bin\openocd.exe"
        "D:\AT32IDE\OpenOCD\bin\openocd.exe"
        "C:\Program Files\AT32IDE\OpenOCD\bin\openocd.exe"
        "C:\Program Files (x86)\AT32IDE\OpenOCD\bin\openocd.exe"
        "C:\openocd\bin\openocd.exe"
        "C:\tools\openocd\bin\openocd.exe"
    ) do (
        if not defined OC if exist %%~P set "OC=%%~P"
    )
)
if not defined OC (
    if not "%OPENOCD_NO_DOWNLOAD%"=="1" if not "%OPENOCD_OFFLINE%"=="1" (
        echo OpenOCD not found locally - downloading the Artery build ...
        for /f "delims=" %%i in ('python "%SCRIPT_DIR%get_openocd.py"') do if not defined OC set "OC=%%i"
    )
)
if not defined OC (
    echo error: OpenOCD not found.
    echo Bundled build should be at: %BUNDLED_OC%
    echo Auto-download was skipped ^(OPENOCD_NO_DOWNLOAD^) or failed ^(no network / no Python^).
    echo Install Artery OpenOCD ^(AT32 IDE or ArteryTek/openocd fork^), add it to PATH,
    echo set OPENOCD=C:\path\to\openocd.exe, or run: python flash\get_openocd.py
    exit /b 2
)

rem Bundled scripts only supply interface/*.cfg; the target definition is in
rem the single unified cfg below, never scripts/target/.  When OpenOCD came from
rem %OPENOCD% / PATH its scripts usually sit next to the binary, so look there.
set "OC_DIR=%~dp0"
for %%O in ("%OC%") do set "OC_DIR=%%~dpO"
set "SCRIPTS_DIR="
if exist "%BUNDLED_SCRIPTS%\interface\stlink.cfg" set "SCRIPTS_DIR=%BUNDLED_SCRIPTS%"
if not defined SCRIPTS_DIR if exist "%OC_DIR%scripts\interface\stlink.cfg" set "SCRIPTS_DIR=%OC_DIR%scripts"
if not defined SCRIPTS_DIR if exist "%OC_DIR%..\scripts\interface\stlink.cfg" set "SCRIPTS_DIR=%OC_DIR%..\scripts"
if not defined SCRIPTS_DIR if exist "%OC_DIR%..\share\openocd\scripts\interface\stlink.cfg" set "SCRIPTS_DIR=%OC_DIR%..\share\openocd\scripts"
set "SCRIPTS_ARG="
if defined SCRIPTS_DIR set SCRIPTS_ARG=-s "%SCRIPTS_DIR%"

if not exist "%UNIFIED_CFG%" (
    echo error: OpenOCD config not found: %UNIFIED_CFG%
    exit /b 2
)

if /i "%PROFILE%"=="stlink" (
    set "IFACE=interface/stlink.cfg"
    set "TRANSPORT=hla_swd"
) else (
    set "IFACE=interface/cmsis-dap.cfg"
    set "TRANSPORT=swd"
)

pushd "%ROOT%" || exit /b 2

if "%ERASE%"=="0" (
    if not exist "%IMAGE%" (
        echo error: firmware image not found: %ROOT%\%IMAGE%
        echo hint: run build.sh first, or pass --image FILE
        popd
        exit /b 2
    )
)

set "IMG_TCL=%IMAGE:\=/%"

if "%DRY_RUN%"=="1" (
    if "%ERASE%"=="1" (
        echo DRY RUN: "%OC%" %SCRIPTS_ARG% -f %IFACE% -c "transport select %TRANSPORT%" -c "adapter speed %SPEED%" -c "set erase_only 1" -f "%UNIFIED_CFG%"
    ) else (
        echo DRY RUN: "%OC%" %SCRIPTS_ARG% -f %IFACE% -c "transport select %TRANSPORT%" -c "adapter speed %SPEED%" -c "set image_path %IMG_TCL%" -f "%UNIFIED_CFG%"
    )
    popd
    exit /b 0
)

if "%ERASE%"=="1" (
    echo Erasing flash via %PROFILE% ^(%TRANSPORT^) with %OC%
    "%OC%" %SCRIPTS_ARG% -f %IFACE% -c "transport select %TRANSPORT%" -c "adapter speed %SPEED%" -c "set erase_only 1" -f "%UNIFIED_CFG%"
) else (
    echo Flashing %IMAGE% via %PROFILE% ^(%TRANSPORT^) with %OC%
    "%OC%" %SCRIPTS_ARG% -f %IFACE% -c "transport select %TRANSPORT%" -c "adapter speed %SPEED%" -c "set image_path %IMG_TCL%" -f "%UNIFIED_CFG%"
)
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%

:usage
echo Usage: flash.bat daplink^|stlink [--erase] [--image FILE]
echo.
echo   daplink  DAP-Link / CMSIS-DAP, SWD
echo   stlink   ST-Link, hla_swd
echo.
echo Environment: OPENOCD, OPENOCD_NO_DOWNLOAD, OPENOCD_URL, OPENOCD_SPEED (kHz),
echo              IMAGE, AT32IDE_DIR, DRY_RUN
exit /b 1
