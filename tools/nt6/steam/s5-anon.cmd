@echo off
dbgprint NT6APP-START
ping -n 15 127.0.0.1 > nul
reg add "HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers" /v "C:\nt6app\steamcmd.exe" /t REG_SZ /d WIN10RTM /f
cd /d C:\nt6app
dbgprint NT6STEAM-RUN1
dbgprint --process --timeout 900 "C:\nt6app\steamcmd.exe +quit"
ping -n 60 127.0.0.1 > nul
taskkill /f /im steamcmd.exe
dbgprint NT6STEAM-RUN2
dbgprint --process --timeout 600 "C:\nt6app\steamcmd.exe +login anonymous +app_info_print 740 +quit"
ping -n 15 127.0.0.1 > nul
taskkill /f /im steamcmd.exe
dbgprint NT6STEAM-RUN3
dbgprint --process --timeout 600 "C:\nt6app\steamcmd.exe -overrideminos +login anonymous +app_info_print 740 +quit"
ping -n 15 127.0.0.1 > nul
taskkill /f /im steamcmd.exe
dbgprint NT6STEAM-DIR
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir C:\nt6app\logs"
for %%f in (C:\nt6app\logs\*.txt) do (
    dbgprint NT6STEAM-FILE %%f
    dbgprint --process --timeout 30 "%WINDIR%\system32\cmd.exe /c type %%f"
)
dbgprint NT6APP-DONE
