#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <sddl.h>
#include <stdio.h>

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
}

static PSID sid_from(const char *text)
{
    PSID sid = NULL;
    ConvertStringSidToSidA(text, &sid);
    return sid;
}

static void query_integrity(HANDLE token, const char *tag)
{
    BYTE buf[64];
    DWORD len = 0;
    TOKEN_MANDATORY_LABEL *label = (TOKEN_MANDATORY_LABEL *)buf;
    BOOL ok = GetTokenInformation(token, TokenIntegrityLevel, buf, sizeof(buf), &len);
    DWORD err = ok ? 0 : GetLastError();
    LPSTR text = NULL;

    if (ok)
        ConvertSidToStringSidA(label->Label.Sid, &text);
    out("TOKENPROBE integridad[%s]=%d err=%lu sid=%s attr=%08lx len=%lu\n", tag, ok, err, text ? text : "-",
        ok ? label->Label.Attributes : 0, len);
    LocalFree(text);
}

static void try_restricted(HANDLE token, DWORD flags, const char *tag, SID_AND_ATTRIBUTES *deny, DWORD ndeny,
                           SID_AND_ATTRIBUTES *restr, DWORD nrestrict, HANDLE *result)
{
    HANDLE restricted = NULL;
    BOOL ok;

    SetLastError(0);
    ok = CreateRestrictedToken(token, flags, ndeny, deny, 0, NULL, nrestrict, restr, &restricted);
    out("TOKENPROBE CreateRestrictedToken[%s flags=%lx deny=%lu restr=%lu]=%d err=%lu\n",
        tag, flags, ndeny, nrestrict, ok, ok ? 0 : GetLastError());
    if (result)
        *result = ok ? restricted : NULL;
    else if (ok)
        CloseHandle(restricted);
}

int main(void)
{
    HANDLE token, restricted = NULL, imp = NULL;
    BYTE groupsbuf[8192], userbuf[256];
    TOKEN_GROUPS *groups = (TOKEN_GROUPS *)groupsbuf;
    TOKEN_USER *user = (TOKEN_USER *)userbuf;
    SID_AND_ATTRIBUTES deny[64], restr[8], empty;
    DWORD len, ndeny = 0, nrestrict = 0, i;
    PSID logon = NULL;
    TOKEN_MANDATORY_LABEL label;
    TOKEN_DEFAULT_DACL dacl;
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    char cmd[MAX_PATH];
    BOOL ok;

    ok = OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &token);
    out("TOKENPROBE OpenProcessToken=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    query_integrity(token, "proceso");
    {
        BYTE aclbuf[64];
        PACL acl = (PACL)aclbuf;
        PSID low = sid_from("S-1-16-4096");
        BOOL okacl = InitializeAcl(acl, sizeof(aclbuf), ACL_REVISION);
        BOOL okace;
        ACE_HEADER *ace = NULL;

        SetLastError(0);
        okace = AddMandatoryAce(acl, ACL_REVISION, 0, SYSTEM_MANDATORY_LABEL_NO_WRITE_UP, low);
        out("TOKENPROBE AddMandatoryAce=%d err=%lu init=%d\n", okace, okace ? 0 : GetLastError(), okacl);
        if (okace && GetAce(acl, 0, (LPVOID *)&ace))
            out("TOKENPROBE ace tipo=%u tam=%u mascara=%lu acl_cuenta=%u\n", ace->AceType, ace->AceSize,
                ((SYSTEM_MANDATORY_LABEL_ACE *)ace)->Mask, acl->AceCount);
    }
    ok = GetTokenInformation(token, TokenGroups, groups, sizeof(groupsbuf), &len);
    out("TOKENPROBE TokenGroups=%d count=%lu err=%lu\n", ok, ok ? groups->GroupCount : 0, ok ? 0 : GetLastError());
    GetTokenInformation(token, TokenUser, user, sizeof(userbuf), &len);
    for (i = 0; ok && i < groups->GroupCount; i++)
    {
        LPSTR text = NULL;
        ConvertSidToStringSidA(groups->Groups[i].Sid, &text);
        out("TOKENPROBE grupo %s attr=%08lx\n", text ? text : "?", groups->Groups[i].Attributes);
        if (groups->Groups[i].Attributes & SE_GROUP_LOGON_ID)
            logon = groups->Groups[i].Sid;
        if (!(groups->Groups[i].Attributes & SE_GROUP_INTEGRITY) && !(groups->Groups[i].Attributes & SE_GROUP_LOGON_ID))
        {
            deny[ndeny].Sid = groups->Groups[i].Sid;
            deny[ndeny].Attributes = 0;
            ndeny++;
        }
        LocalFree(text);
    }

    restr[nrestrict++].Sid = sid_from("S-1-5-32-545");
    restr[nrestrict++].Sid = sid_from("S-1-1-0");
    restr[nrestrict++].Sid = sid_from("S-1-5-12");
    if (logon)
        restr[nrestrict++].Sid = logon;
    restr[nrestrict++].Sid = user->User.Sid;
    for (i = 0; i < nrestrict; i++)
        restr[i].Attributes = 0;

    try_restricted(token, 0, "simple", NULL, 0, NULL, 0, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE, "maxpriv", NULL, 0, NULL, 0, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE, "deny", deny, ndeny, NULL, 0, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE, "restr", NULL, 0, restr, nrestrict, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE | SANDBOX_INERT, "inert", deny, ndeny, restr, nrestrict, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE | WRITE_RESTRICTED, "write", deny, ndeny, restr, nrestrict, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE, "vacio", &empty, 0, &empty, 0, NULL);
    try_restricted(token, DISABLE_MAX_PRIVILEGE, "chrome", deny, ndeny, restr, nrestrict, &restricted);

    if (restricted)
    {
        label.Label.Sid = sid_from("S-1-16-4096");
        label.Label.Attributes = SE_GROUP_INTEGRITY;
        SetLastError(0);
        ok = SetTokenInformation(restricted, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(label.Label.Sid));
        out("TOKENPROBE SetTokenInformation(IntegrityLow)=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        query_integrity(restricted, "tras_low");
        label.Label.Sid = sid_from("S-1-16-16384");
        SetLastError(0);
        ok = SetTokenInformation(restricted, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(label.Label.Sid));
        out("TOKENPROBE SetTokenInformation(IntegritySystem)=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        query_integrity(restricted, "tras_subir");
        dacl.DefaultDacl = NULL;
        SetLastError(0);
        ok = SetTokenInformation(restricted, TokenDefaultDacl, &dacl, sizeof(dacl));
        out("TOKENPROBE SetTokenInformation(DefaultDacl NULL)=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        SetLastError(0);
        ok = DuplicateTokenEx(restricted, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenImpersonation, &imp);
        out("TOKENPROBE DuplicateTokenEx(impersonation)=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        if (ok)
            query_integrity(imp, "duplicado");
        GetSystemDirectoryA(cmd, sizeof(cmd));
        lstrcatA(cmd, "\\cmd.exe /c exit 7");
        SetLastError(0);
        ok = CreateProcessAsUserA(restricted, NULL, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi);
        out("TOKENPROBE CreateProcessAsUser=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        if (ok)
        {
            ResumeThread(pi.hThread);
            WaitForSingleObject(pi.hProcess, 10000);
            GetExitCodeProcess(pi.hProcess, &len);
            out("TOKENPROBE hijo salida=%lu\n", len);
        }
    }
    out("TOKENPROBE fin\n");
    return 0;
}
