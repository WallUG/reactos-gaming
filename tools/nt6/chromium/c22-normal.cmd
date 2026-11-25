@echo off
if exist C:\nt6app\c22f-ejecutado.txt goto :eof
echo 1> C:\nt6app\c22f-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 60 "C:\nt6app\appidprobe.exe"
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-NORMAL
start "" %CHROME% --enable-logging --v=1 --no-first-run --user-data-dir=C:\nt6app\pn https://example.com/
ping -n 120 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-GPUPROC
start "" %CHROME% --enable-logging --v=1 --no-first-run --no-sandbox --in-process-gpu --disable-gpu --user-data-dir=C:\nt6app\pf https://example.com/
ping -n 120 127.0.0.1 > nul
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6APP-DONE
