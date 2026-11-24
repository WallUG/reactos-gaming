@echo off
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint NT6CHROME-APIPROBE
dbgprint --process --timeout 120 "C:\nt6app\apiprobe.exe"
set CHROMEFLAGS=--no-sandbox --disable-gpu --no-first-run --disable-breakpad --enable-logging=stderr --v=0 --user-data-dir=C:\nt6app\perfil
dbgprint NT6CHROME-HEADLESS
dbgprint --process --timeout 300 "C:\nt6app\chrome.exe %CHROMEFLAGS% --headless --dump-dom data:text/html,<p>NT6CHROME-DOM-OK</p>"
dbgprint NT6CHROME-HEADLESS-EXIT
dbgprint NT6CHROME-TASKLIST1
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
taskkill /f /im chrome.exe
dbgprint NT6CHROME-GUI
start "" C:\nt6app\chrome.exe %CHROMEFLAGS% about:blank
ping -n 120 127.0.0.1 > nul
dbgprint NT6CHROME-TASKLIST2
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6CHROME-DIR
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /s C:\nt6app\perfil"
dbgprint NT6APP-DONE
