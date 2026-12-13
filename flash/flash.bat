@echo off
rem Flash AT32L021 through DAP-Link (CMSIS-DAP) or ST-Link using the bundled
rem Artery OpenOCD, then start the app from the flash vector table (a plain
rem `reset exit` leaves this chip in its ROM bootloader and the console is
rem silent).  Usage: flash.bat daplink|stlink [--erase] [--image FILE]

setlocal EnableExtensions DisableDelayedExpansion

rem ---- colour ---------------------------------------------------------------
rem Colours come from cmd's own `color` command, not ANSI escapes: success
rem repaints the console green (0A = black background / light green), failure
rem red (0C), and every run starts from the default scheme (07).  `color`
rem always works in a Windows console, so auto is on unless NO_COLOR / a dumb
rem terminal is set; --no-color (or FLASH_COLOR=never) keeps the window as is.
rem Because `color` repaints the whole buffer, only the verdict is coloured -
rem progress lines keep the default foreground.
set "COLOR_MODE=%FLASH_COLOR%"
if not defined COLOR_MODE set "COLOR_MODE=auto"
for %%A in (%*) do (
    if /i "%%~A"=="--color" set "COLOR_MODE=always"
    if /i "%%~A"=="--no-color" set "COLOR_MODE=never"
)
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
rem -h/--help and the colour switches are valid in any position, including when
rem a wrapper (flash_stlink.bat) has already put the profile in front.
if /i "%~1"=="-h" goto usage
if /i "%~1"=="--help" goto usage
if /i "%~1"=="--color" goto parse
if /i "%~1"=="--no-color" goto parse
if /i "%~1"=="--erase" (
    set "ERASE=1"
    goto parse
)
if /i "%~1"=="--image" (
    if "%~2"=="" (
        if "%C_ON%"=="1" color %C_ERR%
        echo error: --image needs a file argument
        goto usage
    )
    set "IMAGE=%~2"
    shift
    goto parse
)
if "%C_ON%"=="1" color %C_ERR%
echo error: unknown argument: %~1
goto usage

:parsed
rem Start from the default palette so a previous failed run does not tint this
rem one red; the verdict at the end repaints the console green or red.
if "%C_ON%"=="1" color %C_RST%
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
        echo ==^> OpenOCD not found locally - downloading the Artery build ...
        for /f "delims=" %%i in ('python "%SCRIPT_DIR%get_openocd.py"') do if not defined OC set "OC=%%i"
    )
)
if not defined OC (
    if "%C_ON%"=="1" color %C_ERR%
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
    if "%C_ON%"=="1" color %C_ERR%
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
        if "%C_ON%"=="1" color %C_ERR%
        echo error: firmware image not found: %ROOT%\%IMAGE%
        echo run build.sh first, or pass --image FILE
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
    echo ==^> Erasing flash via %PROFILE% [%TRANSPORT%] with %OC%
    "%OC%" %SCRIPTS_ARG% -f %IFACE% -c "transport select %TRANSPORT%" -c "adapter speed %SPEED%" -c "set erase_only 1" -f "%UNIFIED_CFG%"
) else (
    echo ==^> Flashing %IMAGE% via %PROFILE% [%TRANSPORT%] with %OC%
    "%OC%" %SCRIPTS_ARG% -f %IFACE% -c "transport select %TRANSPORT%" -c "adapter speed %SPEED%" -c "set image_path %IMG_TCL%" -f "%UNIFIED_CFG%"
)
set "RC=%ERRORLEVEL%"
if "%RC%"=="0" (
    if "%C_ON%"=="1" color %C_OK%
    if "%ERASE%"=="1" (
        echo   ok erase done
    ) else (
        echo   ok flash done - firmware written and verified
    )
) else (
    if "%C_ON%"=="1" color %C_ERR%
    echo error: flash FAILED ^(OpenOCD exit code %RC%^)
)
popd
exit /b %RC%

:usage
echo Usage: flash.bat daplink^|stlink [--erase] [--image FILE]
echo.
echo   daplink  DAP-Link / CMSIS-DAP, SWD
echo   stlink   ST-Link, hla_swd
echo.
echo Options: --color ^(green/red verdict via cmd color^), --no-color ^(leave the palette alone^)
echo Environment: OPENOCD, OPENOCD_NO_DOWNLOAD, OPENOCD_URL, OPENOCD_SPEED (kHz),
echo              IMAGE, AT32IDE_DIR, DRY_RUN, FLASH_COLOR=auto^|always^|never
exit /b 1
