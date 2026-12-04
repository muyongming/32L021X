@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Flash AT32L021 through DAP-Link (CMSIS-DAP) or ST-Link using Artery OpenOCD.
rem Usage: flash.bat daplink|stlink [--erase] [--image FILE]

set "SCRIPT_DIR=%~dp0"
set "ROOT=%SCRIPT_DIR%.."
set "TARGET_CFG=%SCRIPT_DIR%openocd\at32l021xx.cfg"
set "IMAGE=build\firmware.elf"
set "SPEED=1800"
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
if defined OPENOCD set "OC=%OPENOCD%"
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
    echo error: OpenOCD not found.
    echo Install Artery OpenOCD ^(AT32 IDE or ArteryTek/openocd fork^), add it to PATH,
    echo or set OPENOCD=C:\path\to\openocd.exe
    exit /b 2
)

if /i "%PROFILE%"=="stlink" (
    set "IFACE=interface/stlink.cfg"
    set "TRANSPORT=hla_swd"
) else (
    set "IFACE=interface/cmsis-dap.cfg"
    set "TRANSPORT=swd"
)

if not exist "%TARGET_CFG%" (
    echo error: target config not found: %TARGET_CFG%
    exit /b 2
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

set "IMAGE_TCL=%IMAGE:\=/%"
set "PROG=program %IMAGE_TCL% verify reset exit"
for %%F in ("%IMAGE%") do (
    if /i "%%~xF"==".bin" set "PROG=program %IMAGE_TCL% 0x08000000 verify reset exit"
    if /i "%%~xF"==".hex" set "PROG=program %IMAGE_TCL% 0x08000000 verify reset exit"
)
set "ERASE_ARGS="
set "PROG_ARGS="
if "%ERASE%"=="1" (
    set "ERASE_ARGS=-c erase -c ""reset exit"""
) else (
    set "PROG_ARGS=-c ""%PROG%"""
)

if "%DRY_RUN%"=="1" (
    echo DRY RUN: "%OC%" -f %IFACE% -c "transport select %TRANSPORT%" -f "%TARGET_CFG%" -c "adapter speed %SPEED%" %ERASE_ARGS% %PROG_ARGS%
    popd
    exit /b 0
)

echo Flashing %IMAGE% via %PROFILE% ^(%TRANSPORT^) with %OC%
"%OC%" -f %IFACE% -c "transport select %TRANSPORT%" -f "%TARGET_CFG%" -c "adapter speed %SPEED%" %ERASE_ARGS% %PROG_ARGS%
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%

:usage
echo Usage: flash.bat daplink^|stlink [--erase] [--image FILE]
echo.
echo   daplink  DAP-Link / CMSIS-DAP, SWD
echo   stlink   ST-Link, hla_swd
echo.
echo Environment: OPENOCD, OPENOCD_SPEED (kHz), IMAGE, AT32IDE_DIR, DRY_RUN
exit /b 1
