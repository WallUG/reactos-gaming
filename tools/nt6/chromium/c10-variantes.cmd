@echo off
if exist C:\nt6app\c10d-ejecutado.txt goto :eof
echo 1> C:\nt6app\c10d-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-RUTA %CHROME%
set BASEFLAGS=--enable-logging --v=1 --no-first-run
dbgprint NT6CHROME-A-HEADLESS-NOSANDBOX
dbgprint --process --timeout 240 "%CHROME% %BASEFLAGS% --no-sandbox --user-data-dir=C:\nt6app\pa --headless --dump-dom data:text/html,NT6CHROME-DOM-OK-A"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-B-HEADLESS-SANDBOX
dbgprint --process --timeout 240 "%CHROME% %BASEFLAGS% --user-data-dir=C:\nt6app\pb --headless --dump-dom data:text/html,NT6CHROME-DOM-OK-B"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-C-GUI-NOSANDBOX
start "" %CHROME% %BASEFLAGS% --no-sandbox --user-data-dir=C:\nt6app\pc https://example.com/
ping -n 180 127.0.0.1 > nul
dbgprint NT6CHROME-C-TASKLIST
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-D-GUI-SANDBOX
start "" %CHROME% %BASEFLAGS% --user-data-dir=C:\nt6app\pd https://example.com/
ping -n 180 127.0.0.1 > nul
dbgprint NT6CHROME-D-TASKLIST
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6APP-DONE
