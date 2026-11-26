#include <windows.h>
#include <sddl.h>
#include <stdio.h>

static void out(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
    fflush(stdout);
}

static PSID sid_from(const char *text)
{
    PSID sid = NULL;
    ConvertStringSidToSidA(text, &sid);
    return sid;
}

static HANDLE make_token(HANDLE base, BOOL lockdown)
{
    BYTE buf[4096];
    TOKEN_GROUPS *groups = (TOKEN_GROUPS *)buf;
    SID_AND_ATTRIBUTES restr[40];
    DWORD len = 0, i, count = 0;
    HANDLE token = NULL;

    if (lockdown)
    {
        restr[count].Sid = sid_from("S-1-0-0");
        restr[count++].Attributes = 0;
    }
    else
    {
        BYTE ubuf[256];
        TOKEN_USER *user = (TOKEN_USER *)ubuf;
        GetTokenInformation(base, TokenUser, ubuf, sizeof(ubuf), &len);
        restr[count].Sid = user->User.Sid;
        restr[count++].Attributes = 0;
        GetTokenInformation(base, TokenGroups, buf, sizeof(buf), &len);
        for (i = 0; i < groups->GroupCount && count < 38; i++)
        {
            if (groups->Groups[i].Attributes & SE_GROUP_INTEGRITY)
                continue;
            restr[count].Sid = groups->Groups[i].Sid;
            restr[count++].Attributes = 0;
        }
        restr[count].Sid = sid_from("S-1-5-12");
        restr[count++].Attributes = 0;
    }
    if (!CreateRestrictedToken(base, DISABLE_MAX_PRIVILEGE, 0, NULL, 0, NULL, count, restr, &token))
        out("DESKPROBE CreateRestrictedToken(%d) err=%lu\n", lockdown, GetLastError());
    return token;
}

int main(int argc, char **argv)
{
    HANDLE base, lockdown, initial, imp = NULL;
    HWINSTA winsta;
    HDESK desk;
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    char cmd[] = "C:\\Windows\\system32\\cmd.exe /c exit 7";
    char deskname[256];
    DWORD code = 0, mode;

    for (mode = 0; mode < 3; mode++)
    {
        OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &base);
        lockdown = make_token(base, TRUE);
        initial = make_token(base, FALSE);
        DuplicateTokenEx(initial, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenImpersonation, &imp);

        winsta = CreateWindowStationW(NULL, 0, WINSTA_ALL_ACCESS, NULL);
        out("DESKPROBE modo=%lu CreateWindowStation=%p err=%lu\n", mode, winsta, winsta ? 0 : GetLastError());
        if (mode == 0)
        {
            desk = CreateDesktopA("sbox_prueba", NULL, NULL, 0, GENERIC_ALL, NULL);
            snprintf(deskname, sizeof(deskname), "WinSta0\\sbox_prueba");
        }
        else
        {
            HWINSTA old = GetProcessWindowStation();
            char wsname[128] = "";
            DWORD n;
            SetProcessWindowStation(winsta);
            desk = CreateDesktopA("sbox_prueba2", NULL, NULL, 0, GENERIC_ALL, NULL);
            SetProcessWindowStation(old);
            GetUserObjectInformationA(winsta, UOI_NAME, wsname, sizeof(wsname), &n);
            snprintf(deskname, sizeof(deskname), "%s\\sbox_prueba2", wsname);
        }
        out("DESKPROBE CreateDesktop=%p err=%lu nombre=%s\n", desk, desk ? 0 : GetLastError(), deskname);

        si.lpDesktop = deskname;
        if (!CreateProcessAsUserA(mode == 2 ? lockdown : initial, NULL, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi))
        {
            out("DESKPROBE CreateProcessAsUser err=%lu\n", GetLastError());
            continue;
        }
        if (mode == 2)
            out("DESKPROBE SetThreadToken(hijo)=%d err=%lu\n", SetThreadToken(&pi.hThread, imp), GetLastError());
        ResumeThread(pi.hThread);
        WaitForSingleObject(pi.hProcess, 20000);
        GetExitCodeProcess(pi.hProcess, &code);
        out("DESKPROBE modo=%lu hijo salida=%lx (%s)\n", mode, code,
            mode == 0 ? "token inicial, escritorio en WinSta0" : mode == 1 ? "token inicial, estacion alternativa" : "lockdown + suplantacion, estacion alternativa");
    }
    out("DESKPROBE fin\n");
    return 0;
}
