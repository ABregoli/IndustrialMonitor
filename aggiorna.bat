@echo off
rem Scarica da GitHub l'ultima versione di Industrial Monitor e la compila.
rem Configurazione, database e utenti accanto al programma non vengono toccati.
setlocal EnableExtensions DisableDelayedExpansion

rem L'aggiornamento puo' sostituire anche questo file mentre e' in uso: si lavora su una copia.
if "%~1"=="--copia" goto copia
copy /y "%~f0" "%TEMP%\IndustrialMonitor_aggiorna.bat" >nul || goto errore_copia
"%TEMP%\IndustrialMonitor_aggiorna.bat" --copia "%~dp0."

:copia
title Aggiornamento di Industrial Monitor
cd /d "%~2" || goto fine_errore
set "USCITA=%CD%\build\vs2022\Release"

where git >nul 2>nul || (echo Git non trovato: installarlo da https://git-scm.com & goto fine_errore)
where cmake >nul 2>nul || (echo CMake non trovato: installarlo da https://cmake.org & goto fine_errore)
if not exist ".git" (echo Questa cartella non e' stata scaricata con "git clone": non si puo' aggiornare. & goto fine_errore)

set "RAMO="
for /f "delims=" %%b in ('git branch --show-current') do set "RAMO=%%b"
if not "%RAMO%"=="main" (echo La cartella e' sul branch "%RAMO%", non su main. Per aggiornare: git switch main & goto fine_errore)

rem Un programma aperto non si puo' sostituire.
for %%p in (IndustrialMonitor.exe IndustrialMonitorServer.exe) do if exist "%USCITA%\%%p" (
    ((call ) >>"%USCITA%\%%p") 2>nul || (echo %%p e' aperto: chiuderlo e ripetere l'aggiornamento. & goto fine_errore)
)

echo [1/2] Scarico l'ultima versione da GitHub...
for /f "delims=" %%h in ('git rev-parse HEAD') do set "PRIMA=%%h"
git pull --ff-only origin main || goto errore_scarico
for /f "delims=" %%h in ('git rev-parse HEAD') do set "DOPO=%%h"
if "%PRIMA%"=="%DOPO%" (echo I sorgenti erano gia' aggiornati.) else (
    echo.
    echo Novita':
    git --no-pager log --no-merges --format="  - %%s" %PRIMA%..%DOPO%
)

echo.
echo [2/2] Compilo il programma. La prima volta servono diversi minuti...
if not exist "build\vs2022\IndustrialMonitor.sln" (cmake --preset vs2022 || goto errore_compilazione)
cmake --build --preset release --target IndustrialMonitor IndustrialMonitorServer -- -m -v:m -nologo || goto errore_compilazione

echo.
echo Aggiornamento completato:
git --no-pager log -1 --format="  versione %%h del %%cd" --date=format:"%%d/%%m/%%Y %%H:%%M"
echo   %USCITA%\IndustrialMonitor.exe
echo Se si usano server e client, aggiornarli tutti alla stessa versione.
echo.
pause
exit /b 0

:errore_copia
echo Impossibile scrivere nella cartella temporanea %TEMP%.
goto fine_errore

:errore_scarico
echo.
echo Scaricamento non riuscito: il programma non e' stato modificato.
echo Controllare la connessione, l'accesso a GitHub e che non ci siano modifiche locali ai sorgenti.
goto fine_errore

:errore_compilazione
echo.
echo Compilazione non riuscita. Servono Visual Studio 2022 con "Sviluppo di applicazioni desktop con C++" e Python 3.
echo Corretto il problema, ripetere: i sorgenti sono gia' scaricati.
goto fine_errore

:fine_errore
echo.
echo AGGIORNAMENTO NON COMPLETATO
echo.
pause
exit /b 1
