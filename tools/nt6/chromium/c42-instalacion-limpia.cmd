@echo off
if exist C:\nt6app\c42-ejecutado.txt goto :eof
echo 1> C:\nt6app\c42-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
set OUT=
for %%d in (D E F G H) do if exist %%d:\salida.txt set OUT=%%d:
dbgprint NT6SALIDA=%OUT%
dbgprint NT6INST-RUN
dbgprint --process --timeout 1800 "C:\nt6app\ChromeStandaloneSetup.exe"
dbgprint NT6INST-EXIT
ping -n 60 127.0.0.1 > nul
dir /s /b "%ProgramFiles%\Google\Chrome\Application" > %OUT%\dir-chrome.txt 2>&1
dir /s /b "%ALLUSERSPROFILE%" > %OUT%\dir-allusers.txt 2>&1
dir /s /b "%USERPROFILE%\Desktop" > %OUT%\dir-desktop.txt 2>&1
dir /s /b "%PUBLIC%\Desktop" >> %OUT%\dir-desktop.txt 2>&1
reg query "HKLM\SOFTWARE\Google\Update\Clients" /s > %OUT%\reg-clients.txt 2>&1
reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Google Chrome" /s > %OUT%\reg-uninstall.txt 2>&1
for %%f in (%TEMP%\chrome_installer.log %WINDIR%\Temp\chrome_installer.log %WINDIR%\SystemTemp\chrome_installer.log) do if exist %%f copy /Y %%f %OUT%\ > nul
xcopy /E /I /Y /C "%ALLUSERSPROFILE%\Google\GoogleUpdater" %OUT%\updater > nul 2>&1
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6CHROME-ABRIR
start "" "%ProgramFiles%\Google\Chrome\Application\chrome.exe" https://example.com
ping -n 240 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
xcopy /E /I /Y /C "%LOCALAPPDATA%\Google\Chrome\User Data\Crashpad" %OUT%\crashpad > nul 2>&1
xcopy /E /I /Y /C "%TEMP%\Google\Chrome\User Data\Crashpad" %OUT%\crashpad-temp > nul 2>&1
dir /s /b "%LOCALAPPDATA%\Google" > %OUT%\dir-localappdata.txt 2>&1
dbgprint NT6APP-DONE
