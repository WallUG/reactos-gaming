#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <aclapi.h>
#include <stdio.h>

INT WSAAPI GetAddrInfoExCancel(LPHANDLE lpHandle);

typedef NTSTATUS (NTAPI *PFN_NtOpenKeyEx)(PHANDLE, ACCESS_MASK, PVOID, ULONG);
typedef HRESULT (WINAPI *PFN_WerRegister)(PCWSTR, PVOID);
typedef LONG (WINAPI *PFN_GetPackagePath)(PCWSTR, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_GetPackagesByFamily)(PCWSTR, UINT32 *, PWSTR *, UINT32 *, WCHAR *);

typedef struct
{
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
} USTR;

typedef struct
{
    ULONG Length;
    HANDLE RootDirectory;
    USTR *ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
} OATTR;

static volatile LONG wa_slots[1024];
static volatile LONG wa_done[2];

static DWORD WINAPI wa_thread(LPVOID param)
{
    int i = (int)(INT_PTR)param;
    LONG undesired = 0;
    volatile LONG *addr = &wa_slots[i ? 512 : 0];
    while (*addr == undesired)
        WaitOnAddress(addr, &undesired, sizeof(LONG), 5000);
    wa_done[i] = 1;
    return 0;
}

static HANDLE ci_pipe;
static OVERLAPPED *ci_ov;

static DWORD WINAPI ci_thread(LPVOID param)
{
    Sleep(300);
    return CancelIoEx(ci_pipe, ci_ov) ? 0 : GetLastError();
}

static void check(const char *name, BOOL ok)
{
    printf("APIPROBE %-40s %s (err=%lu)\n", name, ok ? "OK" : "FALLA", ok ? 0UL : GetLastError());
}

int main(void)
{
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    ULONG_PTR lo = 0, hi = 0;
    SYSTEM_INFO si;
    WCHAR buf[LOCALE_NAME_MAX_LENGTH];
    int n;
    char *mem;
    WIN32_MEMORY_RANGE_ENTRY range;
    PROCESS_MITIGATION_DEP_POLICY dep;
    PROCESS_MITIGATION_ASLR_POLICY aslr;
    MEMORY_PRIORITY_INFORMATION mp = { MEMORY_PRIORITY_NORMAL };
    REASON_CONTEXT rc;
    HANDLE pr;
    DYNAMIC_TIME_ZONE_INFORMATION dtzi;
    SIZE_T attrsize = 0;
    LPPROC_THREAD_ATTRIBUTE_LIST attrs;
    HANDLE inherit;
    GROUP_AFFINITY ga;
    WSADATA wsa;
    ADDRINFOEXW hints, *res = NULL;
    HANDLE cancel = NULL;
    int err;

    printf("APIPROBE-START\n");

    GetCurrentThreadStackLimits(&lo, &hi);
    printf("APIPROBE GetCurrentThreadStackLimits low=%p high=%p local=%p\n", (void *)lo, (void *)hi, (void *)&lo);
    check("GetCurrentThreadStackLimits", lo && hi > lo && (ULONG_PTR)&lo > lo && (ULONG_PTR)&lo < hi);

    GetSystemInfo(&si);
    printf("APIPROBE procesadores: sysinfo=%lu active=%lu max=%lu groups=%u active(all)=%lu\n",
           si.dwNumberOfProcessors, GetActiveProcessorCount(0), GetMaximumProcessorCount(0),
           GetMaximumProcessorGroupCount(), GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    check("GetActiveProcessorCount==sysinfo", GetActiveProcessorCount(0) == si.dwNumberOfProcessors);
    SetLastError(0);
    check("GetActiveProcessorCount(5)==0 + ERROR_INVALID_PARAMETER",
          GetActiveProcessorCount(5) == 0 && GetLastError() == ERROR_INVALID_PARAMETER);
    check("GetThreadGroupAffinity", GetThreadGroupAffinity(GetCurrentThread(), &ga) && ga.Mask && ga.Group == 0);

    mem = VirtualAlloc(NULL, 65536, MEM_COMMIT, PAGE_READWRITE);
    memset(mem, 0x5a, 65536);
    check("DiscardVirtualMemory", DiscardVirtualMemory(mem, 65536) == ERROR_SUCCESS);
    range.VirtualAddress = mem;
    range.NumberOfBytes = 65536;
    check("PrefetchVirtualMemory", PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0));
    range.VirtualAddress = (PVOID)0x10;
    SetLastError(0);
    printf("APIPROBE PrefetchVirtualMemory(0x10)=%d err=%lu\n",
           PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0), GetLastError());

    check("GetProcessMitigationPolicy(DEP)",
          GetProcessMitigationPolicy(GetCurrentProcess(), ProcessDEPPolicy, &dep, sizeof(dep)));
    printf("APIPROBE DEP Enable=%u Permanent=%u\n", dep.Enable, dep.Permanent);
    check("GetProcessMitigationPolicy(ASLR)",
          GetProcessMitigationPolicy(GetCurrentProcess(), ProcessASLRPolicy, &aslr, sizeof(aslr)));
    SetLastError(0);
    check("GetProcessMitigationPolicy(tam. malo) ERROR_INVALID_PARAMETER",
          !GetProcessMitigationPolicy(GetCurrentProcess(), ProcessASLRPolicy, &aslr, 1) &&
          GetLastError() == ERROR_INVALID_PARAMETER);
    aslr.Flags = 0;
    check("SetProcessMitigationPolicy(ASLR=0)", SetProcessMitigationPolicy(ProcessASLRPolicy, &aslr, sizeof(aslr)));

    SetLastError(0);
    printf("APIPROBE SetProcessInformation(MemoryPriority)=%d err=%lu\n",
           SetProcessInformation(GetCurrentProcess(), ProcessMemoryPriority, &mp, sizeof(mp)), GetLastError());
    SetLastError(0);
    printf("APIPROBE SetThreadInformation(MemoryPriority)=%d err=%lu\n",
           SetThreadInformation(GetCurrentThread(), ThreadMemoryPriority, &mp, sizeof(mp)), GetLastError());

    rc.Version = POWER_REQUEST_CONTEXT_VERSION;
    rc.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    rc.Reason.SimpleReasonString = L"apiprobe";
    pr = PowerCreateRequest(&rc);
    check("PowerCreateRequest", pr != INVALID_HANDLE_VALUE);
    check("PowerSetRequest", PowerSetRequest(pr, PowerRequestDisplayRequired));
    check("PowerClearRequest", PowerClearRequest(pr, PowerRequestDisplayRequired));
    check("CloseHandle(power request)", CloseHandle(pr));

    n = ResolveLocaleName(L"en", buf, LOCALE_NAME_MAX_LENGTH);
    printf("APIPROBE ResolveLocaleName(en)=%d '%ls'\n", n, n ? buf : L"");
    check("ResolveLocaleName(en)", n > 0);
    n = ResolveLocaleName(NULL, buf, LOCALE_NAME_MAX_LENGTH);
    printf("APIPROBE ResolveLocaleName(NULL)=%d '%ls'\n", n, n ? buf : L"");

    check("SetDefaultDllDirectories(DEFAULT_DIRS)", SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
    check("LoadLibraryW(version.dll) con DEFAULT_DIRS", LoadLibraryW(L"version.dll") != NULL);
    check("LoadLibraryExW(SEARCH_SYSTEM32)", LoadLibraryExW(L"shlwapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32) != NULL);
    SetLastError(0);
    check("LoadLibraryExW(SYSTEM32, inexistente) falla",
          LoadLibraryExW(L"nt6-no-existe.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32) == NULL);

    {
        PFN_WerRegister reg = (PFN_WerRegister)GetProcAddress(k32, "WerRegisterRuntimeExceptionModule");
        PFN_GetPackagePath gpp = (PFN_GetPackagePath)GetProcAddress(k32, "GetPackagePathByFullName");
        PFN_GetPackagesByFamily gpf = (PFN_GetPackagesByFamily)GetProcAddress(k32, "GetPackagesByPackageFamily");
        UINT32 len = 0, count = 0, blen = 0;
        check("WerRegisterRuntimeExceptionModule", reg && reg(L"C:\\nt6app\\x.dll", (PVOID)1) == S_OK);
        check("WerRegisterRuntimeExceptionModule(duplicado) falla", reg && reg(L"C:\\nt6app\\x.dll", (PVOID)1) != S_OK);
        check("GetPackagePathByFullName==ERROR_NOT_FOUND", gpp && gpp(L"x_1.0.0.0_x86__abc", &len, NULL) == ERROR_NOT_FOUND);
        check("GetPackagesByPackageFamily count=0", gpf && gpf(L"x_abc", &count, NULL, &blen, NULL) == ERROR_SUCCESS && count == 0);
    }

    check("GetDynamicTimeZoneInformation", GetDynamicTimeZoneInformation(&dtzi) != TIME_ZONE_ID_INVALID);
    printf("APIPROBE TZ bias=%ld std='%ls' key='%ls'\n", dtzi.Bias, dtzi.StandardName, dtzi.TimeZoneKeyName);

    InitializeProcThreadAttributeList(NULL, 1, 0, &attrsize);
    attrs = HeapAlloc(GetProcessHeap(), 0, attrsize);
    check("InitializeProcThreadAttributeList", InitializeProcThreadAttributeList(attrs, 1, 0, &attrsize));
    inherit = GetStdHandle(STD_OUTPUT_HANDLE);
    check("UpdateProcThreadAttribute(HANDLE_LIST)",
          UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &inherit, sizeof(inherit), NULL, NULL));
    DeleteProcThreadAttributeList(attrs);

    check("SetProcessDEPPolicy(ENABLE)", SetProcessDEPPolicy(PROCESS_DEP_ENABLE));

    {
        PFN_NtOpenKeyEx p = (PFN_NtOpenKeyEx)GetProcAddress(nt, "NtOpenKeyEx");
        USTR name = { 0, 0, L"\\Registry\\Machine\\Software" };
        OATTR oa = { sizeof(OATTR), NULL, &name, 0x40, NULL, NULL };
        HANDLE key = NULL;
        NTSTATUS st;
        name.Length = (USHORT)(wcslen(name.Buffer) * sizeof(WCHAR));
        name.MaximumLength = name.Length + sizeof(WCHAR);
        st = p ? p(&key, KEY_READ, &oa, 0) : (NTSTATUS)0xC0000139;
        printf("APIPROBE NtOpenKeyEx status=0x%08lx key=%p\n", (ULONG)st, key);
        check("NtOpenKeyEx", st == 0 && key);
    }

    WSAStartup(MAKEWORD(2, 2), &wsa);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    err = GetAddrInfoExW(L"localhost", L"80", NS_DNS, NULL, &hints, &res, NULL, NULL, NULL, NULL);
    printf("APIPROBE GetAddrInfoExW(localhost)=%d res=%p family=%d\n", err, res, res ? res->ai_family : -1);
    check("GetAddrInfoExW", err == 0 && res && res->ai_addr);
    FreeAddrInfoExW(res);
    check("GetAddrInfoExCancel(handle desconocido)==WSA_INVALID_HANDLE",
          GetAddrInfoExCancel(&cancel) == WSA_INVALID_HANDLE);

    {
        BYTE world[SECURITY_MAX_SID_SIZE];
        DWORD wsize = sizeof(world);
        EXPLICIT_ACCESSW ea;
        PSECURITY_DESCRIPTOR sd = NULL;
        ULONG sdsize = 0;
        BOOL present = FALSE, defaulted;
        PACL dacl = NULL;
        DWORD rc;
        CreateWellKnownSid(WinWorldSid, NULL, world, &wsize);
        ZeroMemory(&ea, sizeof(ea));
        ea.grfAccessPermissions = GENERIC_READ;
        ea.grfAccessMode = SET_ACCESS;
        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        ea.Trustee.ptstrName = (LPWSTR)world;
        rc = BuildSecurityDescriptorW(NULL, NULL, 1, &ea, 0, NULL, NULL, &sdsize, &sd);
        if (rc == ERROR_SUCCESS && sd)
            GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted);
        printf("APIPROBE BuildSecurityDescriptorW rc=%lu size=%lu valid=%d dacl=%d aces=%d\n", rc, sdsize,
               sd ? IsValidSecurityDescriptor(sd) : 0, present, dacl ? dacl->AceCount : -1);
        check("BuildSecurityDescriptorW", rc == ERROR_SUCCESS && sd && IsValidSecurityDescriptor(sd) && present && dacl && dacl->AceCount == 1);
        LocalFree(sd);
    }

    {
        ULONG num = 0, cch = 0;
        WCHAR langs[256];
        BOOL ok = GetThreadPreferredUILanguages(0x38, &num, NULL, &cch);
        printf("APIPROBE GetThreadPreferredUILanguages(0x38,NULL) ok=%d num=%lu cch=%lu err=%lu\n", ok, num, cch, ok ? 0UL : GetLastError());
        cch = 256;
        ok = ok && GetThreadPreferredUILanguages(0x38, &num, langs, &cch);
        printf("APIPROBE GetThreadPreferredUILanguages primero='%ls' num=%lu\n", ok ? langs : L"", num);
        check("GetThreadPreferredUILanguages", ok && num >= 1 && langs[0]);
    }

    {
        HANDLE t0 = CreateThread(NULL, 0, wa_thread, (LPVOID)0, 0, NULL);
        HANDLE t1 = CreateThread(NULL, 0, wa_thread, (LPVOID)1, 0, NULL);
        LONG undesired = 0;
        DWORD start;
        BOOL r;
        Sleep(300);
        wa_slots[0] = 1;
        WakeByAddressAll((PVOID)&wa_slots[0]);
        check("WaitOnAddress hilo 0 despierta", WaitForSingleObject(t0, 3000) == WAIT_OBJECT_0 && wa_done[0]);
        check("WakeByAddressAll no despierta otra direccion del cubo", !wa_done[1]);
        wa_slots[512] = 1;
        WakeByAddressSingle((PVOID)&wa_slots[512]);
        check("WaitOnAddress hilo 1 despierta", WaitForSingleObject(t1, 3000) == WAIT_OBJECT_0 && wa_done[1]);
        start = GetTickCount();
        wa_slots[1] = 0;
        r = WaitOnAddress(&wa_slots[1], &undesired, sizeof(LONG), 200);
        printf("APIPROBE WaitOnAddress timeout r=%d err=%lu ms=%lu\n", r, GetLastError(), GetTickCount() - start);
        check("WaitOnAddress timeout -> ERROR_TIMEOUT", !r && GetLastError() == ERROR_TIMEOUT);
    }

    {
        OVERLAPPED ov;
        char buf[16];
        DWORD n = 0, rc;
        HANDLE cli, th;
        BOOL r;
        ci_pipe = CreateNamedPipeW(L"\\\\.\\pipe\\nt6cancel", PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                   PIPE_TYPE_BYTE | PIPE_WAIT, 1, 512, 512, 0, NULL);
        cli = CreateFileW(L"\\\\.\\pipe\\nt6cancel", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        ZeroMemory(&ov, sizeof(ov));
        ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        ci_ov = &ov;
        r = ReadFile(ci_pipe, buf, sizeof(buf), NULL, &ov);
        printf("APIPROBE CancelIoEx: ReadFile pendiente r=%d err=%lu\n", r, GetLastError());
        th = CreateThread(NULL, 0, ci_thread, NULL, 0, NULL);
        WaitForSingleObject(th, 5000);
        GetExitCodeThread(th, &rc);
        r = GetOverlappedResult(ci_pipe, &ov, &n, TRUE);
        printf("APIPROBE CancelIoEx desde otro hilo rc=%lu; GetOverlappedResult=%d err=%lu\n", rc, r, GetLastError());
        check("CancelIoEx cancela E/S de otro hilo", rc == 0 && !r && GetLastError() == ERROR_OPERATION_ABORTED);
        SetLastError(0);
        r = CancelIoEx(ci_pipe, NULL);
        check("CancelIoEx sin E/S pendiente -> ERROR_NOT_FOUND", !r && GetLastError() == ERROR_NOT_FOUND);
        CloseHandle(cli);
        CloseHandle(ci_pipe);
    }

    {
        WIN32_FIND_DATAW fd;
        HANDLE fh = FindFirstFileExW(L"C:\\nt6app\\*", FindExInfoBasic, &fd, FindExSearchNameMatch, NULL,
                                     FIND_FIRST_EX_LARGE_FETCH);
        check("FindFirstFileExW(FindExInfoBasic, LARGE_FETCH)", fh != INVALID_HANDLE_VALUE);
        if (fh != INVALID_HANDLE_VALUE)
            FindClose(fh);
    }

    printf("APIPROBE-END\n");
    return 0;
}
