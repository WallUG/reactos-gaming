@echo off
if exist C:\nt6app\ejecutado.txt goto :eof
echo 1> C:\nt6app\ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint NT6DACL-USUARIO
dbgprint --process --timeout 60 "C:\nt6app\daclprobe.exe"
reg delete HKLM\SOFTWARE\NT6Probe /f
dbgprint NT6DACL-SERVICIO
sc create daclprobe binPath= C:\nt6app\daclprobe.exe type= own
sc start daclprobe
ping -n 40 127.0.0.1 > nul
dbgprint NT6APP-DONE
