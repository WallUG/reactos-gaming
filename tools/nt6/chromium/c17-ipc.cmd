@echo off
if exist C:\nt6app\c17-ejecutado.txt goto :eof
echo 1> C:\nt6app\c17-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
set F=--enable-logging --v=1 --no-first-run --no-sandbox --disable-breakpad
dbgprint NT6CHROME-E-SIN-IPCZ
start "" %CHROME% %F% --disable-features=MojoIpcz --user-data-dir=C:\nt6app\pe https://example.com/
ping -n 150 127.0.0.1 > nul
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-F-GPU-EN-PROCESO
start "" %CHROME% %F% --in-process-gpu --disable-gpu --user-data-dir=C:\nt6app\pf https://example.com/
ping -n 150 127.0.0.1 > nul
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-G-UN-PROCESO
start "" %CHROME% %F% --single-process --disable-gpu --user-data-dir=C:\nt6app\pg https://example.com/
ping -n 150 127.0.0.1 > nul
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6APP-DONE
