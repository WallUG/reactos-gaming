@echo off
if exist C:\nt6app\c41-ejecutado.txt goto :eof
echo 1> C:\nt6app\c41-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-NORMAL
start "" %CHROME% --enable-logging --v=1 --no-first-run --user-data-dir=C:\nt6app\pt https://example.com/
ping -n 240 127.0.0.1 > nul
C:\nt6app\frente.exe
ping -n 30 127.0.0.1 > nul
start "" %CHROME% --user-data-dir=C:\nt6app\pt https://en.wikipedia.org/wiki/ReactOS
ping -n 200 127.0.0.1 > nul
C:\nt6app\frente.exe
ping -n 60 127.0.0.1 > nul
start "" %CHROME% --user-data-dir=C:\nt6app\pt https://www.google.com/search?q=ReactOS
ping -n 200 127.0.0.1 > nul
C:\nt6app\frente.exe
ping -n 60 127.0.0.1 > nul
taskkill /f /im chrome.exe
ping -n 15 127.0.0.1 > nul
dbgprint NT6APP-DONE
