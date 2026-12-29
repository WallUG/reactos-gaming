@echo off
dbgprint NT6APP-START
ping -n 20 127.0.0.1 > nul
reg add "HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers" /v "C:\nt6app\steamcmd.exe" /t REG_SZ /d WIN7SP1 /f
reg add "HKLM\Software\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\steamcmd.exe" /v GlobalFlag /t REG_DWORD /d 2 /f
dbgprint NT6STEAM-REG
dbgprint --process --timeout 30 "%WINDIR%\system32\reg.exe query \"HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers\""
dbgprint NT6STEAM-RUN1
cd /d C:\nt6app
dbgprint --process --timeout 900 "C:\nt6app\steamcmd.exe +quit"
dbgprint NT6STEAM-RUN1-EXIT %ERRORLEVEL%
ping -n 30 127.0.0.1 > nul
dbgprint NT6STEAM-TASKLIST
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6STEAM-DIR
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /s C:\nt6app"
dbgprint NT6STEAM-LOGS
for %%f in (C:\nt6app\logs\*.txt) do (
    dbgprint NT6STEAM-FILE %%f
    dbgprint --process --timeout 30 "%WINDIR%\system32\cmd.exe /c type %%f"
)
dbgprint NT6APP-DONE
