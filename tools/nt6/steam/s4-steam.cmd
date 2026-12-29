@echo off
dbgprint NT6APP-START
for %%t in (sync module) do (
    dbgprint NT6SUITE kernel32 %%t
    dbgprint --process --timeout 300 "%WINDIR%\bin\kernel32_winetest.exe %%t"
)
ping -n 10 127.0.0.1 > nul
reg add "HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers" /v "C:\nt6app\steamcmd.exe" /t REG_SZ /d WIN7SP1 /f
reg add "HKLM\Software\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\steamcmd.exe" /v GlobalFlag /t REG_DWORD /d 2 /f
cd /d C:\nt6app
dbgprint NT6STEAM-RUN1
dbgprint --process --timeout 900 "C:\nt6app\steamcmd.exe +quit"
dbgprint NT6STEAM-RUN1-EXIT
ping -n 60 127.0.0.1 > nul
dbgprint NT6STEAM-TASKLIST1
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im steamcmd.exe
reg delete "HKLM\Software\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\steamcmd.exe" /f
dbgprint NT6STEAM-RUN2
dbgprint --process --timeout 600 "C:\nt6app\steamcmd.exe +login anonymous +quit"
dbgprint NT6STEAM-RUN2-EXIT
ping -n 20 127.0.0.1 > nul
dbgprint NT6STEAM-TASKLIST2
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6STEAM-DIR
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir C:\nt6app C:\nt6app\logs C:\nt6app\dumps"
dbgprint NT6STEAM-LOGS
for %%f in (C:\nt6app\logs\*.txt) do (
    dbgprint NT6STEAM-FILE %%f
    dbgprint --process --timeout 30 "%WINDIR%\system32\cmd.exe /c type %%f"
)
dbgprint NT6APP-DONE
