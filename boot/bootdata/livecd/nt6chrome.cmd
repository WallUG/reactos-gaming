@echo off
rem Este guion se lanza desde la clave RunOnce del registro, que el
rem instalador crea al terminar la segunda etapa. Instala Google Chrome si
rem todavia no esta en el sistema y lo abre con una pagina de ejemplo.
rem
rem Los marcadores van al puerto de depuracion (y no a la consola) para poder
rem saber desde el log de serie que ha pasado con cada paso.
dbgprint NT6CHROME-RUN-START

cd /d %WINDIR%\bin

rem El instalador de Chrome muestra una ventana de error si algo falla. Con
rem ErrorMode 2 los errores se van al log en vez de parar la instalacion con
rem un dialogo.
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f > nul

set CHROME=%ProgramFiles%\Google\Chrome\Application\chrome.exe
set INSTALLER=%WINDIR%\bin\ChromeStandaloneSetup.exe

if exist "%CHROME%" goto :launch

dbgprint NT6CHROME-INSTALL
if not exist "%INSTALLER%" (
    dbgprint NT6CHROME-NO-INSTALLER
    goto :done
)
dbgprint --process --timeout 1800 "%INSTALLER%"
dbgprint NT6CHROME-INSTALL-END

if not exist "%CHROME%" (
    dbgprint NT6CHROME-NOT-INSTALLED
    goto :done
)

:launch
rem El directorio de perfil tiene que estar en un sitio escribible: en el
rem CD no lo hay, y Chrome se niega a arrancar con el perfil en solo lectura.
if not exist "%WINDIR%\chrome-pt" mkdir "%WINDIR%\chrome-pt"
dbgprint NT6CHROME-LAUNCH
start "" "%CHROME%" --no-first-run --user-data-dir="%WINDIR%\chrome-pt" https://example.com/
dbgprint NT6CHROME-LAUNCHED

:done
ping -n 60 127.0.0.1 > nul
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6CHROME-RUN-DONE
