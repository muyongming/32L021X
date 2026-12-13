@echo off
call "%~dp0flash.bat" daplink %*
exit /b %ERRORLEVEL%
