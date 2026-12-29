#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <aclapi.h>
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

static void dump_token(void)
{
    HANDLE tok;
    BYTE buf[256];
    DWORD len;
    LPSTR s = NULL;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok) &&
        GetTokenInformation(tok, TokenUser, buf, sizeof(buf), &len) &&
        ConvertSidToStringSidA(((TOKEN_USER *)buf)->User.Sid, &s))
    {
        out("DACLPROBE usuario %s\n", s);
        LocalFree(s);
    }
}

static void probe(const char *tag, REGSAM access)
{
    HKEY key;
    PACL dacl = NULL, newdacl;
    PSECURITY_DESCRIPTOR sd = NULL;
    ACL_SIZE_INFORMATION info;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    PSID auth = NULL;
    LPSTR sddl = NULL;
    DWORD r, size, i;
    LPVOID ace;

    r = RegCreateKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\NT6Probe\\ClientStateMedium", 0, NULL, 0, access, NULL, &key, NULL);
    out("DACLPROBE %s RegCreateKeyEx(0x%lx)=%lu\n", tag, (unsigned long)access, r);
    if (r)
        return;

    r = GetSecurityInfo(key, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, NULL, NULL, &dacl, NULL, &sd);
    out("DACLPROBE %s GetSecurityInfo=%lu dacl=%p\n", tag, r, dacl);
    if (r == 0 && ConvertSecurityDescriptorToStringSecurityDescriptorA(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &sddl, NULL))
    {
        out("DACLPROBE %s sddl %s\n", tag, sddl);
        LocalFree(sddl);
    }
    if (r)
    {
        RegCloseKey(key);
        return;
    }

    AllocateAndInitializeSid(&nt, 1, SECURITY_AUTHENTICATED_USER_RID, 0, 0, 0, 0, 0, 0, 0, &auth);
    memset(&info, 0, sizeof(info));
    if (dacl)
        GetAclInformation(dacl, &info, sizeof(info), AclSizeInformation);
    size = sizeof(ACL) + info.AclBytesInUse + sizeof(ACCESS_ALLOWED_ACE) + GetLengthSid(auth);
    newdacl = LocalAlloc(LPTR, size);
    out("DACLPROBE %s InitializeAcl=%d err=%lu\n", tag, InitializeAcl(newdacl, size, ACL_REVISION), GetLastError());
    for (i = 0; dacl && i < info.AceCount; i++)
    {
        if (GetAce(dacl, i, &ace))
        {
            SetLastError(0);
            if (!AddAce(newdacl, ACL_REVISION, MAXDWORD, ace, ((PACE_HEADER)ace)->AceSize))
                out("DACLPROBE %s AddAce %lu err=%lu\n", tag, i, GetLastError());
        }
    }
    SetLastError(0);
    out("DACLPROBE %s AddAccessAllowedAceEx=%d err=%lu\n", tag,
        AddAccessAllowedAceEx(newdacl, ACL_REVISION, CONTAINER_INHERIT_ACE | INHERIT_ONLY_ACE,
                              KEY_READ | KEY_SET_VALUE | KEY_CREATE_SUB_KEY, auth), GetLastError());
    r = SetSecurityInfo(key, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, NULL, NULL, newdacl, NULL);
    out("DACLPROBE %s SetSecurityInfo=%lu\n", tag, r);
    r = SetSecurityInfo(key, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION, NULL, NULL, newdacl, NULL);
    out("DACLPROBE %s SetSecurityInfo(UNPROTECTED)=%lu\n", tag, r);

    LocalFree(newdacl);
    FreeSid(auth);
    LocalFree(sd);
    RegCloseKey(key);
}

int main(void)
{
    dump_token();
    probe("KEY_WRITE", KEY_WRITE);
    probe("KEY_WRITE|WRITE_DAC", KEY_WRITE | WRITE_DAC);
    probe("KEY_ALL_ACCESS", KEY_ALL_ACCESS);
    out("DACLPROBE fin\n");
    Sleep(2000);
    return 0;
}
