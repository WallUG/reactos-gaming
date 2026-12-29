@echo off
if exist C:\nt6app\c7-ejecutado.txt goto :eof
echo 1> C:\nt6app\c7-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
for %%I in ("%ProgramFiles%\Google\Chrome\Application\chrome.exe") do set CHROME=%%~sI
set LOGFLAGS=--enable-logging --v=0 --no-first-run
dbgprint NT6CHROME-HEADLESS
dbgprint --process --timeout 300 "%CHROME% %LOGFLAGS% --log-file=C:\nt6app\headless.log --headless --dump-dom data:text/html,<p>NT6CHROME-DOM-OK</p>"
dbgprint NT6CHROME-HEADLESS-EXIT
taskkill /f /im chrome.exe
dbgprint NT6CHROME-GUI
start "" %CHROME% %LOGFLAGS% --log-file=C:\nt6app\gui.log https://example.com/
ping -n 240 127.0.0.1 > nul
dbgprint NT6CHROME-TASKLIST
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6CHROME-LOG-HEADLESS
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c type C:\nt6app\headless.log"
dbgprint NT6CHROME-LOG-GUI
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c type C:\nt6app\gui.log"
dbgprint NT6APP-DONE
