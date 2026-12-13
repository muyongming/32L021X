@echo off
rem Debug-CLI interactive test: sends commands over the debug UART and prints replies.
setlocal EnableExtensions DisableDelayedExpansion
set "PY=%~dp0cli_test.py"
set "PYTHON=python"
where python >nul 2>&1 || set "PYTHON=py -3"
%PYTHON% "%PY%" %*
exit /b %ERRORLEVEL%
