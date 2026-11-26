@echo off
if exist C:\nt6app\c37-ejecutado.txt goto :eof
echo 1> C:\nt6app\c37-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
mkdir C:\nt6app\dumps
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-NORMAL
start "" %CHROME% --enable-logging --v=1 --no-first-run --user-data-dir=C:\nt6app\pt --ipc-connection-timeout=120 https://example.com/
ping -n 240 127.0.0.1 > nul
C:\nt6app\frente.exe
ping -n 90 127.0.0.1 > nul
taskkill /f /im chrome.exe
ping -n 15 127.0.0.1 > nul
dbgprint NT6APP-DONE
