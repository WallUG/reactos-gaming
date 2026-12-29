@echo off
if exist C:\nt6app\s12-ejecutado.txt goto :eof
echo 1> C:\nt6app\s12-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
dbgprint NT6STEAM-INSTALAR
dbgprint --process --timeout 600 "C:\nt6app\SteamSetup.exe /S"
dir "%ProgramFiles%\Steam" > C:\nt6app\dir-steam.txt 2>&1
dbgprint NT6STEAM-ARRANCAR
start "" "%ProgramFiles%\Steam\Steam.exe" -cef-disable-gpu -cef-disable-gpu-compositing
set /a N=0
:esperar
if exist "%ProgramFiles%\Steam\logs\webhelper.txt" goto :webhelper
set /a N+=1
if %N% GEQ 150 goto :webhelper
ping -n 11 127.0.0.1 > nul
goto :esperar
:webhelper
dbgprint NT6STEAM-WEBHELPER
ping -n 900 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe steam.exe"
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe steamwebhelper.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im steamwebhelper.exe
taskkill /f /im steam.exe
ping -n 15 127.0.0.1 > nul
set OUT=
for %%d in (D E F G H) do if exist %%d:\salida.txt set OUT=%%d:
dbgprint NT6SALIDA=%OUT%
xcopy /E /I /Y "%ProgramFiles%\Steam\logs" %OUT%\steamlogs
copy /Y C:\nt6app\dir-steam.txt %OUT%\
dbgprint NT6APP-DONE
