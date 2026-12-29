@echo off
dbgprint NT6APP-START
ping -n 15 127.0.0.1 > nul
reg add "HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers" /v "C:\nt6app\steamcmd.exe" /t REG_SZ /d WIN10RTM /f
cd /d C:\nt6app
del /q C:\nt6app\logs\*.txt
dbgprint NT6STEAM-DEPOT
dbgprint --process --timeout 900 "C:\nt6app\steamcmd.exe -overrideminos +force_install_dir C:\nt6app\sdk1007 +login anonymous +app_update 1007 validate +quit"
ping -n 15 127.0.0.1 > nul
taskkill /f /im steamcmd.exe
dbgprint NT6STEAM-DIR
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /s C:\nt6app\sdk1007"
for %%f in (C:\nt6app\logs\*.txt) do (
    dbgprint NT6STEAM-FILE %%f
    dbgprint --process --timeout 30 "%WINDIR%\system32\cmd.exe /c type %%f"
)
dbgprint NT6APP-DONE
