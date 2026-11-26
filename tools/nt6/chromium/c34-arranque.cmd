@echo off
if exist C:\nt6app\c34c-ejecutado.txt goto :eof
echo 1> C:\nt6app\c34c-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
mkdir C:\nt6app\dumps
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
dbgprint NT6CHROME-NORMAL
start "" %CHROME% --enable-logging --v=1 --no-first-run --user-data-dir=C:\nt6app\pt https://example.com/
ping -n 35 127.0.0.1 > nul
for /L %%N in (1,1,8) do (
  C:\nt6app\dumpproc.exe chrome.exe C:\nt6app\dumps
  ping -n 3 127.0.0.1 > nul
)
ping -n 120 127.0.0.1 > nul
C:\nt6app\frente.exe
ping -n 30 127.0.0.1 > nul
taskkill /f /im chrome.exe
ping -n 15 127.0.0.1 > nul
dbgprint NT6APP-DONE
