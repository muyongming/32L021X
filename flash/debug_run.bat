@echo off
rem One-shot debug: flash -> reset -> capture USART1 (PA9/PA10) log -> startup checks.
rem Requires Python 3 + pyserial. Run as Administrator if the debugger needs it.
setlocal EnableExtensions DisableDelayedExpansion

set "PY=%~dp0debug_run.py"
set "PYTHON=python"
where python >nul 2>&1 || set "PYTHON=py -3"

echo.
echo ==== AT32L021 one-shot debug ====
echo.

%PYTHON% "%PY%" %*
exit /b %ERRORLEVEL%
