@echo off
rem Starts the relay server on this PC. Double-click it. Close the window to stop the server.
rem Needs nothing installed: without Python 3.8 or newer it downloads a private copy into this folder.
rem   Start-Relay.bat --check play.example.com:22600   tests whether a server answers
setlocal
title NASCAR relay server
cd /d "%~dp0"
if not defined RELAY_PORT set RELAY_PORT=22600
set PYVER=3.12.10
set PYSHA=4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3
set PY=

if exist python\python.exe set PY=python\python.exe
if defined PY goto ready
py -3 -c "import sys; sys.exit(sys.version_info < (3, 8))" >nul 2>&1
if not errorlevel 1 set PY=py -3
if defined PY goto ready
python -c "import sys; sys.exit(sys.version_info < (3, 8))" >nul 2>&1
if not errorlevel 1 set PY=python
if defined PY goto ready

echo Downloading Python %PYVER% from python.org into this folder (11 MB, once)...
curl.exe -fsSL -o python.zip https://www.python.org/ftp/python/%PYVER%/python-%PYVER%-embed-amd64.zip
if errorlevel 1 goto nopython
certutil -hashfile python.zip SHA256 | findstr /i %PYSHA% >nul
if errorlevel 1 goto nopython
mkdir python 2>nul
tar.exe -xf python.zip -C python
if errorlevel 1 goto nopython
del python.zip
set PY=python\python.exe

:ready
if not "%~1"=="" goto run
netsh advfirewall firewall show rule name="NASCAR relay UDP %RELAY_PORT%" >nul 2>&1
if not errorlevel 1 goto run
echo Windows asks once for permission to open UDP port %RELAY_PORT% in its firewall.
powershell -NoProfile -Command "Start-Process netsh -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList 'advfirewall firewall add rule name=\"NASCAR relay UDP %RELAY_PORT%\" dir=in action=allow protocol=UDP localport=%RELAY_PORT%'" 2>nul
netsh advfirewall firewall show rule name="NASCAR relay UDP %RELAY_PORT%" >nul 2>&1
if errorlevel 1 echo The port was not opened. Other PCs cannot reach this server until it is.

:run
%PY% -u nascar_relay.py %*
echo.
pause
exit /b

:nopython
rmdir /s /q python 2>nul
del python.zip 2>nul
echo The download failed. Check the internet connection, or install Python from https://www.python.org and try again.
pause
exit /b 1
