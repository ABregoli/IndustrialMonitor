@echo off
rem Crea l'amministratore del server (o ne reimposta la password), mostra l'impronta e avvia il servizio.
setlocal EnableExtensions DisableDelayedExpansion
set "IM_FILE=%~f0"
title Industrial Monitor Server
set "PATH=%SystemRoot%\System32;%PATH%"
whoami /groups | find "S-1-16-12288" >nul || (
    powershell -NoProfile -Command "Start-Process -FilePath $env:IM_FILE -Verb RunAs"
    exit /b
)
net stop IndustrialMonitorServer >nul 2>nul
"%~dp0IndustrialMonitorServer.exe" --admin
if errorlevel 1 echo Amministratore non creato: i client non potranno collegarsi finche' non si ripete l'operazione.
echo.
echo Impronta da confrontare al primo accesso dei client:
"%~dp0IndustrialMonitorServer.exe" --fingerprint
echo.
net start IndustrialMonitorServer
echo.
pause
