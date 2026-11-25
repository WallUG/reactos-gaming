@echo off
if exist C:\nt6app\c23-ejecutado.txt goto :eof
echo 1> C:\nt6app\c23-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
set F=--enable-logging --v=1 --no-first-run
dbgprint NT6CHROME-V1-NOSANDBOX
start "" %CHROME% %F% --no-sandbox --user-data-dir=C:\nt6app\v1 https://example.com/
ping -n 120 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-V2-NOSANDBOX-NOGPU
start "" %CHROME% %F% --no-sandbox --disable-gpu --user-data-dir=C:\nt6app\v2 https://example.com/
ping -n 120 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-V3-SANDBOX-NOGPU
start "" %CHROME% %F% --disable-gpu --user-data-dir=C:\nt6app\v3 https://example.com/
ping -n 120 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6APP-DONE
