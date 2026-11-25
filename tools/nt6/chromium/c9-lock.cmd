@echo off
if exist C:\nt6app\c9-ejecutado.txt goto :eof
echo 1> C:\nt6app\c9-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint NT6BCRYPT
dbgprint --process --timeout 300 "C:\nt6app\bcrypt_winetest.exe bcrypt"
dbgprint NT6LOCK
dbgprint --process --timeout 120 "C:\nt6app\lockprobe.exe"
dbgprint NT6APP-DONE
