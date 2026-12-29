#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <sddl.h>
#include <stdio.h>

static void try_pipe(const char *label, DWORD open_mode, LPCWSTR sddl)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    PSECURITY_DESCRIPTOR sd = NULL;
    WCHAR name[64];
    HANDLE h;
    static int n;

    if (sddl)
    {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, NULL))
        {
            printf("PIPEPROBE %-36s SDDL fallo err=%lu\n", label, GetLastError());
            return;
        }
        sa.lpSecurityDescriptor = sd;
    }
    swprintf(name, 64, L"\\\\.\\pipe\\nt6probe_%lu_%d", GetCurrentProcessId(), n++);
    SetLastError(0);
    h = CreateNamedPipeW(name, open_mode, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                         2, 512, 512, 0, sddl ? &sa : NULL);
    printf("PIPEPROBE %-36s %s err=%lu\n", label, h != INVALID_HANDLE_VALUE ? "OK" : "FALLA", GetLastError());
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    LocalFree(sd);
}

int main(void)
{
    printf("PIPEPROBE-START\n");
    try_pipe("duplex", PIPE_ACCESS_DUPLEX, NULL);
    try_pipe("duplex+FIRST_INSTANCE", PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE, NULL);
    try_pipe("duplex+SD(D:)", PIPE_ACCESS_DUPLEX, L"D:(A;;GA;;;WD)");
    try_pipe("duplex+SD(S:ML untrusted)", PIPE_ACCESS_DUPLEX, L"S:(ML;;;;;S-1-16-0)");
    try_pipe("duplex+SD(S:ML LW NW)", PIPE_ACCESS_DUPLEX, L"S:(ML;;NW;;;LW)");
    try_pipe("FIRST+SD(S:ML untrusted)", PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE, L"S:(ML;;;;;S-1-16-0)");
    try_pipe("control: SD(S:ML HI) debe fallar", PIPE_ACCESS_DUPLEX, L"S:(ML;;NW;;;HI)");
    try_pipe("control: SD(S:AU) debe fallar", PIPE_ACCESS_DUPLEX, L"S:(AU;SA;GA;;;WD)");
    printf("PIPEPROBE-END\n");
    return 0;
}
