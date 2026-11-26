@echo off
if exist C:\nt6app\c30-ejecutado.txt goto :eof
echo 1> C:\nt6app\c30-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
mkdir C:\nt6app\dumps
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-NORMAL
start "" %CHROME% --enable-logging --v=1 --no-first-run --user-data-dir=C:\nt6app\pt https://example.com/
ping -n 200 127.0.0.1 > nul
dbgprint --process --timeout 120 "C:\nt6app\kdbreak.exe chrome.exe"
ping -n 60 127.0.0.1 > nul
dbgprint --process --timeout 120 "C:\nt6app\kdbreak.exe chrome.exe"
dbgprint --process --timeout 60 "C:\nt6app\winlist.exe chrome.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
ping -n 15 127.0.0.1 > nul
dbgprint NT6APP-DONE
