@echo off
rem Diagnostico del servicio PlugPlay: que estado tiene y que error devuelve
rem al arrancarlo. El resultado se deja en un fichero que se puede leer desde
rem fuera con mtools.
dbgprint NT6DIAG-START
cd /d C:\nt6app
if not exist C:\nt6app mkdir C:\nt6app
sc query PlugPlay > C:\nt6app\sc.txt 2>&1
sc queryex PlugPlay >> C:\nt6app\sc.txt 2>&1
sc start PlugPlay >> C:\nt6app\sc.txt 2>&1
ping -n 20 127.0.0.1 > nul
sc query PlugPlay >> C:\nt6app\sc.txt 2>&1
echo --- >> C:\nt6app\sc.txt
sc query DcomLaunch >> C:\nt6app\sc.txt 2>&1
echo --- >> C:\nt6app\sc.txt
reg query "HKLM\SYSTEM\CurrentControlSet\Services\PlugPlay" >> C:\nt6app\sc.txt 2>&1
echo --- >> C:\nt6app\sc.txt
dir C:\ReactOS\system32\umpnpmgr.dll >> C:\nt6app\sc.txt 2>&1
echo --- >> C:\nt6app\sc.txt
tasklist >> C:\nt6app\sc.txt 2>&1
dbgprint NT6DIAG-DONE
