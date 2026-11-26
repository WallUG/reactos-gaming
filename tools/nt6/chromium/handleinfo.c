#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>

typedef NTSTATUS (NTAPI *PNTQUERYOBJECT)(HANDLE, ULONG, PVOID, ULONG, PULONG);

static void describe(HANDLE proc, DWORD pid, ULONG value)
{
    PNTQUERYOBJECT query = (PNTQUERYOBJECT)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryObject");
    BYTE buf[1024];
    HANDLE local;
    UNICODE_STRING *text = (UNICODE_STRING *)buf;
    WCHAR type[128] = L"?", name[256] = L"";

    if (!DuplicateHandle(proc, (HANDLE)(ULONG_PTR)value, GetCurrentProcess(), &local, 0, FALSE, DUPLICATE_SAME_ACCESS))
    {
        printf("HANDLEINFO pid=%lu h=%lx duplicar err=%lu\n", pid, value, GetLastError());
        return;
    }
    if (!query(local, 2, buf, sizeof(buf), NULL))
        swprintf(type, 128, L"%.*s", text->Length / 2, text->Buffer);
    if (!query(local, 1, buf, sizeof(buf), NULL) && text->Buffer)
        swprintf(name, 256, L"%.*s", text->Length / 2, text->Buffer);
    printf("HANDLEINFO pid=%lu h=%lx tipo=%ls nombre=%ls", pid, value, type, name);
    if (!wcscmp(type, L"Thread"))
        printf(" tid=%lu senalado=%lu", GetThreadId(local), WaitForSingleObject(local, 0));
    else if (!wcscmp(type, L"Process"))
        printf(" proceso=%lu senalado=%lu", GetProcessId(local), WaitForSingleObject(local, 0));
    else
        printf(" senalado=%lu", WaitForSingleObject(local, 0));
    printf("\n");
    CloseHandle(local);
}

int main(int argc, char **argv)
{
    PROCESSENTRY32 pe = { sizeof(pe) };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    DWORD best = 0;
    SIZE_T bestmem = 0;
    int i;

    for (BOOL ok = Process32First(snap, &pe); ok; ok = Process32Next(snap, &pe))
    {
        if (_stricmp(pe.szExeFile, argv[1]))
            continue;
        if (pe.cntThreads > bestmem)
        {
            bestmem = pe.cntThreads;
            best = pe.th32ProcessID;
        }
    }
    CloseHandle(snap);
    if (!best)
    {
        printf("HANDLEINFO sin proceso\n");
        return 1;
    }
    HANDLE proc = OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, best);
    THREADENTRY32 te = { sizeof(te) };
    DWORD main_tid = 0;
    snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
    {
        if (te.th32OwnerProcessID == best && (!main_tid || te.th32ThreadID < main_tid))
            main_tid = te.th32ThreadID;
    }
    CloseHandle(snap);
    HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, main_tid);
    CONTEXT ctx = { 0 };
    DWORD words[4] = { 0 };
    ctx.ContextFlags = CONTEXT_CONTROL;
    SuspendThread(thread);
    GetThreadContext(thread, &ctx);
    ReadProcessMemory(proc, (PVOID)(ULONG_PTR)ctx.Esp, words, sizeof(words), NULL);
    ResumeThread(thread);
    printf("HANDLEINFO principal tid=%lu eip=%lx pila=%lx %lx %lx %lx\n", main_tid, ctx.Eip, words[0], words[1], words[2], words[3]);
    describe(proc, best, words[2]);
    for (i = 2; i < argc; i++)
        describe(proc, best, strtoul(argv[i], NULL, 16));
    return 0;
}
