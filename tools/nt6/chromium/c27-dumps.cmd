@echo off
if exist C:\nt6app\c27b-ejecutado.txt goto :eof
echo 1> C:\nt6app\c27b-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
mkdir C:\nt6app\dumps
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-NORMAL
start "" %CHROME% --enable-logging --v=1 --vmodule=*mojo*=3,*channel*=3,*child_process*=3,*sandbox*=3 --no-first-run --user-data-dir=C:\nt6app\pt https://example.com/
ping -n 10 127.0.0.1 > nul
for /L %%N in (1,1,25) do (
  dbgprint --process --timeout 30 "C:\nt6app\handleinfo.exe chrome.exe"
  ping -n 4 127.0.0.1 > nul
)
ping -n 60 127.0.0.1 > nul
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
ping -n 15 127.0.0.1 > nul
dbgprint NT6APP-DONE
