#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

int main(void)
{
    SECURITY_DESCRIPTOR sd;
    ACL acl;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), &sd, FALSE };
    HANDLE rw, ro = NULL, w = NULL;
    BOOL ok;

    printf("ROSHM-START\n");
    InitializeAcl(&acl, sizeof(acl), ACL_REVISION);
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, &acl, FALSE);
    rw = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, 65536, NULL);
    printf("ROSHM CreateFileMapping(DACL vacia)=%p err=%lu\n", rw, rw ? 0UL : GetLastError());
    ok = DuplicateHandle(GetCurrentProcess(), rw, GetCurrentProcess(), &ro, FILE_MAP_READ, FALSE, 0);
    printf("ROSHM Duplicate(FILE_MAP_READ)=%d err=%lu\n", ok, ok ? 0UL : GetLastError());
    SetLastError(0);
    ok = DuplicateHandle(GetCurrentProcess(), ro, GetCurrentProcess(), &w, SECTION_MAP_WRITE, FALSE, 0);
    printf("ROSHM Duplicate(ro -> SECTION_MAP_WRITE)=%d err=%lu (Windows: 0, err=5)\n", ok, ok ? 0UL : GetLastError());
    printf("ROSHM MapViewOfFile(ro, FILE_MAP_WRITE)=%p err=%lu (Windows: NULL)\n",
           MapViewOfFile(ro, FILE_MAP_WRITE, 0, 0, 0), GetLastError());
    printf("ROSHM-END\n");
    return 0;
}
