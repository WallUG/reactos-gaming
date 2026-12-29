@echo off
if exist C:\nt6app\ejecutado.txt goto :eof
echo 1> C:\nt6app\ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 120 "C:\nt6app\apiprobe.exe"
set __COMPAT_LAYER=WIN10RTM
dbgprint NT6INST-RUN
dbgprint --process --timeout 3000 "C:\nt6app\ChromeStandaloneSetup.exe"
dbgprint NT6INST-EXIT
dbgprint NT6INST-TASKLIST
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6INST-DIRS
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /s /b C:\PROGRA~1\Google"
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /s /b %LOCALAPPDATA%\Google"
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /s /b C:\ProgramData\Google"
dbgprint NT6INST-LOGS
for /r C:\ProgramData\Google %%f in (*.log) do (
    dbgprint NT6INST-FILE %%f
    dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c type ""%%f"""
)
for /r %LOCALAPPDATA%\Google %%f in (*.log) do (
    dbgprint NT6INST-FILE %%f
    dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c type ""%%f"""
)
for %%f in (%TEMP%\chrome_installer.log %WINDIR%\Temp\chrome_installer.log %WINDIR%\SystemTemp\chrome_installer.log) do (
    if exist %%f (
        dbgprint NT6INST-FILE %%f
        dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c type %%f"
    )
)
dbgprint NT6APP-DONE
