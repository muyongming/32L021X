@echo off
rem Prepare the Artery OpenOCD: %OPENOCD% if set, else the copy under
rem tools\artery-openocd, else download the prebuilt bundle once.
rem (ASCII only: cmd.exe mangles non-ASCII lines inside batch files.)
rem   get_openocd.bat            prepare and print the path
rem   get_openocd.bat --check    only check, never download
rem   get_openocd.bat --force    ignore the cached zip, download again
python "%~dp0get_openocd.py" %*
exit /b %ERRORLEVEL%
