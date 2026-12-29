@echo off
if exist C:\nt6app\ejecutado.txt goto :eof
echo 1> C:\nt6app\ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint NT6INST-RUN
start "" C:\nt6app\ChromeStandaloneSetup.exe
ping -n 420 127.0.0.1 > nul
dbgprint NT6SVC-QUERY
dbgprint --process --timeout 60 "%WINDIR%\system32\sc.exe query type= service state= all"
for %%s in (GoogleUpdaterInternalService159.0.8140.0 GoogleUpdaterService159.0.8140.0) do (
    dbgprint NT6SVC-QC %%s
    dbgprint --process --timeout 60 "%WINDIR%\system32\sc.exe qc %%s"
    dbgprint NT6SVC-START %%s
    dbgprint --process --timeout 120 "%WINDIR%\system32\sc.exe start %%s --com-service"
    ping -n 20 127.0.0.1 > nul
    dbgprint --process --timeout 60 "%WINDIR%\system32\sc.exe query %%s"
)
dbgprint NT6UPDLOG
dbgprint --process --timeout 60 "%WINDIR%\system32\taskkill.exe /f /im ChromeStandaloneSetup.exe"
dbgprint --process --timeout 60 "%WINDIR%\system32\taskkill.exe /f /im updater.exe"
ping -n 10 127.0.0.1 > nul
copy "%ProgramFiles%\Google\GoogleUpdater\updater.log" C:\nt6app\updlog.txt
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c type C:\nt6app\updlog.txt"
dbgprint NT6INST-TASKLIST
dbgprint --process --timeout 60 "%WINDIR%\system32\tasklist.exe"
dbgprint NT6APP-DONE
