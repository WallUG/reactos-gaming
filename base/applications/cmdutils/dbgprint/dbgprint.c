/*
 * PROJECT:         ReactOS DbgPrint Utility
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/applications/cmdutils/dbgprint/dbgprint.c
 * PURPOSE:         outputs a text via DbgPrint API
 * PROGRAMMERS:     Johannes Anderwald (johannes.anderwald@reactos.org)
 *                  Christoph von Wittich (Christoph_vW@ReactOS.org)
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <tchar.h>
//#include <debug.h>
#include <stdio.h>
#include <stdlib.h>

int _tmain(int argc, TCHAR ** argv)
{
    TCHAR * buf;
    size_t bufsize;
    int i;
    size_t offset;

    bufsize = 0;
    for(i = 1; i < argc; i++)
    {
        bufsize += _tcslen(argv[i]) + 1;
    }

    if (!bufsize)
    {
        return -1;
    }

    if (_tcsstr(argv[1], "--winetest") && (argc == 3))
    {
        char   psBuffer[128];
        char   psBuffer2[128];
        char   *nlptr2;
        char   cmd[255];
        char   test[300];
        FILE   *pPipe;
        FILE   *pPipe2;

        /* get available tests */
        strcpy(cmd, argv[2]);
        strcat(cmd, " --list");
        pPipe = _tpopen(cmd, "r");
        if (pPipe != NULL)
        {
            while(fgets(psBuffer, 128, pPipe))
            {
                if (psBuffer[0] == ' ')
                {
                    strcpy(cmd, argv[2]);
                    strcat(cmd, " ");
                    strcat(cmd, psBuffer+4);
                    /* run the current test */
                    strcpy(test, "\n\nRunning ");
                    strcat(test, cmd);
                    OutputDebugStringA(test);
                    pPipe2 = _popen(cmd, "r");
                    if (pPipe2 != NULL)
                    {
                        while(fgets(psBuffer2, 128, pPipe2))
                        {
                            nlptr2 = strchr(psBuffer2, '\n');
                            if (nlptr2)
                                *nlptr2 = '\0';
                            puts(psBuffer2);
                            if (nlptr2)
                                *nlptr2 = '\n';
                            OutputDebugStringA(psBuffer2);
                        }
                        _pclose(pPipe2);
                    }
                }
            }
            _pclose(pPipe);
        }
    }
    else if (_tcsstr(argv[1], "--process") && (argc == 3))
    {
        char   psBuffer[128];
        FILE   *pPipe;

        pPipe = _tpopen(argv[2], "r");
        if (pPipe != NULL)
        {
            while(fgets(psBuffer, 128, pPipe))
            {
                puts(psBuffer);
                OutputDebugStringA(psBuffer);
            }
            _pclose(pPipe);
        }
    }
    else if (_tcsstr(argv[1], "--process") && (argc == 5) && _tcsstr(argv[2], "--timeout"))
    {
        /*
         * The same as --process, but the command is killed when it takes
         * longer than the given number of seconds. A test that hangs would
         * otherwise block the script that launched it forever, and with it
         * every test that comes after.
         */
        char            psBuffer[256];
        char            szLine[1024];
        TCHAR           szCommand[1024];
        SECURITY_ATTRIBUTES sa;
        HANDLE          hReadPipe;
        HANDLE          hWritePipe;
        HANDLE          hJob;
        STARTUPINFO     si;
        PROCESS_INFORMATION pi;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
        DWORD           dwTimeout;
        DWORD           dwStarted;
        BOOL            bTimedOut = FALSE;
        size_t          nLine = 0;

        dwTimeout = (DWORD)_tstoi(argv[3]) * 1000;

        /* The command is run through the shell, the same way _tpopen does */
        _sntprintf(szCommand, sizeof(szCommand) / sizeof(szCommand[0]) - 1,
                   _T("cmd.exe /c %s"), argv[4]);
        szCommand[sizeof(szCommand) / sizeof(szCommand[0]) - 1] = _T('\0');

        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = NULL;
        sa.bInheritHandle = TRUE;

        if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0))
        {
            OutputDebugStringA("dbgprint: the pipe of the process could not be created\n");
            return -1;
        }

        /* The process and everything it starts go in a job: killing the job
         * kills the whole tree, and so does closing it. */
        hJob = CreateJobObject(NULL, NULL);
        if (hJob)
        {
            ZeroMemory(&jeli, sizeof(jeli));
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(hJob, JobObjectExtendedLimitInformation,
                                    &jeli, sizeof(jeli));
        }

        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = hWritePipe;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

        ZeroMemory(&pi, sizeof(pi));

        if (!CreateProcess(NULL, szCommand, NULL, NULL, TRUE,
                           hJob ? CREATE_SUSPENDED : 0, NULL, NULL, &si, &pi))
        {
            CloseHandle(hReadPipe);
            CloseHandle(hWritePipe);
            if (hJob)
                CloseHandle(hJob);
            OutputDebugStringA("dbgprint: the process could not be started\n");
            return -1;
        }

        if (hJob && !AssignProcessToJobObject(hJob, pi.hProcess))
        {
            /* The job is of no use, but the process has to run anyway */
            CloseHandle(hJob);
            hJob = NULL;
        }
        ResumeThread(pi.hThread);

        /* The parent does not write to the pipe: when the child is gone, the
         * pipe is broken and PeekNamedPipe says so. */
        CloseHandle(hWritePipe);

        dwStarted = GetTickCount();

        for (;;)
        {
            DWORD   dwAvailable = 0;
            DWORD   dwRead = 0;

            /* The child is done when it is not running any more */
            if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0)
                break;

            /* The deadline is checked on every turn, also when the child is
             * writing all the time */
            if (dwTimeout && GetTickCount() - dwStarted >= dwTimeout)
            {
                bTimedOut = TRUE;
                if (hJob)
                    TerminateJobObject(hJob, 1);
                else
                    TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 1000);
                break;
            }

            if (PeekNamedPipe(hReadPipe, NULL, 0, NULL, &dwAvailable, NULL) &&
                dwAvailable > 0 &&
                ReadFile(hReadPipe, psBuffer, sizeof(psBuffer) - 1, &dwRead, NULL) &&
                dwRead > 0)
            {
                for (i = 0; i < (int)dwRead; i++)
                {
                    if (nLine + 1 < sizeof(szLine))
                        szLine[nLine++] = psBuffer[i];
                    if (psBuffer[i] == '\n')
                    {
                        szLine[nLine] = '\0';
                        puts(szLine);
                        OutputDebugStringA(szLine);
                        nLine = 0;
                    }
                }
                continue;
            }

            Sleep(50);
        }

        /* Whatever the child left in the pipe. The read is not blocking: a
         * process that is not in the job could still hold the pipe open and
         * this code must not wait for it. */
        for (;;)
        {
            DWORD   dwAvailable = 0;
            DWORD   dwRead = 0;

            if (!PeekNamedPipe(hReadPipe, NULL, 0, NULL, &dwAvailable, NULL) || dwAvailable == 0)
                break;
            if (!ReadFile(hReadPipe, psBuffer, sizeof(psBuffer) - 1, &dwRead, NULL) || dwRead == 0)
                break;

            for (i = 0; i < (int)dwRead; i++)
            {
                if (nLine + 1 < sizeof(szLine))
                    szLine[nLine++] = psBuffer[i];
                if (psBuffer[i] == '\n')
                {
                    szLine[nLine] = '\0';
                    puts(szLine);
                    OutputDebugStringA(szLine);
                    nLine = 0;
                }
            }
        }
        if (nLine > 0)
        {
            szLine[nLine] = '\0';
            puts(szLine);
            OutputDebugStringA(szLine);
        }

        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(hReadPipe);
        if (hJob)
        {
            /* Whatever is left of the tree dies with the job */
            CloseHandle(hJob);
        }

        if (bTimedOut)
        {
            OutputDebugStringA("dbgprint: the process was killed after the timeout\n");
            return 2;
        }
    }
    else
    {
        buf = HeapAlloc(GetProcessHeap(), 0, (bufsize+1) * sizeof(TCHAR));
        if (!buf)
        {
            return -1;
        }

        offset = 0;
        for(i = 1; i < argc; i++)
        {
            size_t length = _tcslen(argv[i]);
            _tcsncpy(&buf[offset], argv[i], length);
            offset += length;
            if (i + 1 < argc)
            {
                buf[offset] = _T(' ');
            }
            else
            {
                buf[offset] = _T('\n');
                buf[offset+1] = _T('\0');
            }
            offset++;
        }
        _putts(buf);
        OutputDebugString(buf);
        HeapFree(GetProcessHeap(), 0, buf);
    }
    return 0;
}
