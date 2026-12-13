@echo off
call "%~dp0flash.bat" stlink %*
exit /b %ERRORLEVEL%
