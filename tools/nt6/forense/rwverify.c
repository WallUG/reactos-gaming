/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Temporary forensic: cached vs uncached read verification
 */

/* INCLUDES *****************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* DEFINES ******************************************************************/

#define RWVERIFY_TAG            'vRwI'
#define RWVERIFY_CHUNK_SIZE     (64 * 1024)
#define RWVERIFY_ALIGNMENT      512
#define RWVERIFY_INITIAL_DELAY  (5 * 10 * 1000 * 1000LL)
#define RWVERIFY_PERIOD         (30 * 10 * 1000 * 1000LL)

typedef struct _RWVERIFY_FILE
{
    PCWSTR RelativePath;
    ULONG Attempts;
    ULONG Mismatches;
    BOOLEAN DirectUnsupported;
    BOOLEAN BufferedUnsupported;
    PCSTR RequiredExport;
    BOOLEAN CheckImage;
    BOOLEAN ImageUnsupported;
    ULONG64 ImageHash;
} RWVERIFY_FILE, *PRWVERIFY_FILE;

/* GLOBALS ******************************************************************/

static RWVERIFY_FILE RwvFiles[] =
{
    { L"\\system32\\ole32.dll", 0, 0, FALSE, FALSE, "DestroyRunningObjectTable", TRUE, FALSE, 0 },
    { L"\\system32\\combase.dll", 0, 0, FALSE, FALSE, NULL, TRUE, FALSE, 0 },
    { L"\\system32\\mlang.dll", 0, 0, FALSE, FALSE, "GetGlobalFontLinkObject", TRUE, FALSE, 0 },
    { L"\\system32\\gdiplus.dll", 0, 0, FALSE, FALSE, "GdipCreateBitmapFromScan0", TRUE, FALSE, 0 },
    { L"\\system32\\ntdll.dll", 0, 0, FALSE, FALSE, NULL, FALSE, FALSE, 0 },
    { L"\\winsxs\\x86_microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982_none_deadbeef\\comctl32.dll", 0, 0, FALSE, FALSE, "CreatePropertySheetPageW", TRUE, FALSE, 0 },
    { L"\\system32\\ntoskrnl.exe", 0, 0, FALSE, FALSE, NULL, FALSE, FALSE, 0 },
};

static ULONG RwvPasses;
static ULONG RwvTotalMismatches;

/* HELPERS ******************************************************************/

static
ULONG64
RwvHash(
    _In_ const UCHAR* Buffer,
    _In_ ULONG Length)
{
    ULONG64 Hash = 14695981039346656037ULL;
    ULONG i;

    for (i = 0; i < Length; ++i)
    {
        Hash ^= Buffer[i];
        Hash *= 1099511628211ULL;
    }

    return Hash;
}

static
NTSTATUS
RwvOpenFile(
    _In_ PCWSTR Path,
    _In_ BOOLEAN Unbuffered,
    _Out_ PHANDLE Handle)
{
    UNICODE_STRING FileName;
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatusBlock;

    RtlInitUnicodeString(&FileName, Path);
    InitializeObjectAttributes(&ObjectAttributes,
                               &FileName,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);

    return ZwCreateFile(Handle,
                        FILE_READ_DATA | SYNCHRONIZE,
                        &ObjectAttributes,
                        &IoStatusBlock,
                        NULL,
                        FILE_ATTRIBUTE_NORMAL,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        FILE_OPEN,
                        FILE_SYNCHRONOUS_IO_NONALERT |
                        FILE_NON_DIRECTORY_FILE |
                        (Unbuffered ? FILE_NO_INTERMEDIATE_BUFFERING : 0),
                        NULL,
                        0);
}

static
NTSTATUS
RwvReadChunk(
    _In_ HANDLE Handle,
    _Out_ PVOID Buffer,
    _In_ ULONG64 Offset,
    _In_ ULONG Length)
{
    IO_STATUS_BLOCK IoStatusBlock;
    LARGE_INTEGER ByteOffset;

    ByteOffset.QuadPart = Offset;

    return ZwReadFile(Handle,
                      NULL,
                      NULL,
                      NULL,
                      &IoStatusBlock,
                      Buffer,
                      Length,
                      &ByteOffset,
                      NULL);
}

static
BOOLEAN
RwvStrEqual(
    _In_ PCSTR A,
    _In_ PCSTR B)
{
    ULONG n = 0;

    while ((n < 256) && (*A != 0) && (*A == *B))
    {
        ++A;
        ++B;
        ++n;
    }

    return (n < 256) && (*A == *B);
}

/* Map the file as an image section and verify the mapped copy exposes the
 * required export, plus monitor the export region for changes. This tests
 * the MM image-mapping/page-in path that regular file reads do not cover. */
static
VOID
RwvVerifyMappedImage(
    _In_ PCWSTR FullPath,
    _In_ PRWVERIFY_FILE File)
{
    UNICODE_STRING PathString;
    UNICODE_STRING Name;
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK IoStatusBlock;
    HANDLE FileHandle = NULL, SectionHandle = NULL;
    PVOID BaseAddress = NULL;
    SIZE_T ViewSize = 0;
    NTSTATUS Status;

    RtlInitUnicodeString(&PathString, FullPath);
    RtlInitUnicodeString(&Name, FullPath);
    InitializeObjectAttributes(&Attributes,
                               &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);

    Status = ZwOpenFile(&FileHandle,
                        FILE_GENERIC_READ | SYNCHRONIZE,
                        &Attributes,
                        &IoStatusBlock,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(Status))
    {
        if (!File->ImageUnsupported)
        {
            File->ImageUnsupported = TRUE;
            DPRINT1("RWVERIFY: image open failed %wZ status 0x%08lx\n", &PathString, Status);
        }
        return;
    }

    Status = ZwCreateSection(&SectionHandle,
                             SECTION_MAP_READ | SECTION_QUERY,
                             NULL,
                             NULL,
                             PAGE_READONLY,
                             SEC_IMAGE,
                             FileHandle);
    if (!NT_SUCCESS(Status))
    {
        if (!File->ImageUnsupported)
        {
            File->ImageUnsupported = TRUE;
            DPRINT1("RWVERIFY: image section failed %wZ status 0x%08lx\n", &PathString, Status);
        }
        ZwClose(FileHandle);
        return;
    }

    Status = ZwMapViewOfSection(SectionHandle,
                                NtCurrentProcess(),
                                &BaseAddress,
                                0,
                                0,
                                NULL,
                                &ViewSize,
                                ViewUnmap,
                                0,
                                PAGE_READONLY);
    if (!NT_SUCCESS(Status) || BaseAddress == NULL)
    {
        if (!File->ImageUnsupported)
        {
            File->ImageUnsupported = TRUE;
            DPRINT1("RWVERIFY: image map failed %wZ status 0x%08lx\n", &PathString, Status);
        }
        ZwClose(SectionHandle);
        ZwClose(FileHandle);
        return;
    }

    {
        PIMAGE_DOS_HEADER DosHeader = BaseAddress;

        if ((DosHeader->e_magic == IMAGE_DOS_SIGNATURE) &&
            (DosHeader->e_lfanew >= 0x40) && (DosHeader->e_lfanew <= 0x1000))
        {
            PIMAGE_NT_HEADERS NtHeaders = (PVOID)((PUCHAR)BaseAddress + DosHeader->e_lfanew);

            if (NtHeaders->Signature == IMAGE_NT_SIGNATURE)
            {
                PIMAGE_EXPORT_DIRECTORY ExportDirectory;
                ULONG ExportSize;
                ULONG64 ImageSize, ExportRva;

                /* Keep every read inside the mapped view. A zeroed or
                 * garbled image must not send us walking into the void
                 * (that is exactly the failure being diagnosed). */
                ImageSize = NtHeaders->OptionalHeader.SizeOfImage;
                if (ImageSize == 0 || ImageSize > ViewSize)
                    ImageSize = ViewSize;
                ExportRva = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
                ExportSize = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size;

                if ((ExportRva == 0) || (ExportSize == 0) ||
                    (ExportRva >= ImageSize) ||
                    ((ExportRva + (ULONG64)ExportSize) > ImageSize))
                {
                    DPRINT1("RWVERIFY: image %wZ has no in-bounds export directory (rva %I64x size %lu image %I64u)\n",
                            &PathString, ExportRva, ExportSize, ImageSize);
                }
                else
                {
                ExportDirectory = (PVOID)((PUCHAR)BaseAddress + ExportRva);

                if (ExportDirectory->NumberOfNames != 0 && ExportSize != 0)
                {
                    ULONG64 Hash = RwvHash((PUCHAR)ExportDirectory, ExportSize);

                    if (File->ImageHash == 0)
                    {
                        File->ImageHash = Hash;
                    }
                    else if (File->ImageHash != Hash)
                    {
                        DPRINT1("RWVERIFY: IMAGE HASH CHANGED %wZ %I64x -> %I64x\n",
                                &PathString, File->ImageHash, Hash);
                        File->ImageHash = Hash;
                    }

                    if ((File->RequiredExport != NULL) &&
                        (ExportDirectory->AddressOfNames != 0) &&
                        (ExportDirectory->AddressOfNames < ImageSize) &&
                        (((ULONG64)ExportDirectory->AddressOfNames +
                          ((ULONG64)ExportDirectory->NumberOfNames * sizeof(ULONG))) <= ImageSize))
                    {
                        PULONG AddressOfNames = (PULONG)((PUCHAR)BaseAddress + ExportDirectory->AddressOfNames);
                        ULONG i;
                        BOOLEAN Found = FALSE;

                        for (i = 0; (i < ExportDirectory->NumberOfNames) && (i < 4096); ++i)
                        {
                            PCHAR NameString;

                            if ((AddressOfNames[i] == 0) ||
                                (AddressOfNames[i] >= (ULONG)ImageSize))
                            {
                                continue;
                            }

                            NameString = (PCHAR)((PUCHAR)BaseAddress + AddressOfNames[i]);

                            if (RwvStrEqual(NameString, File->RequiredExport))
                            {
                                Found = TRUE;
                                break;
                            }
                        }

                        if (!Found)
                        {
                            DPRINT1("RWVERIFY: MAPPED IMAGE MISSING EXPORT '%s' in %wZ (names %lu)\n",
                                    File->RequiredExport, &PathString, ExportDirectory->NumberOfNames);
                        }
                    }
                }
                else
                {
                    DPRINT1("RWVERIFY: image %wZ has empty exports (names %lu size %lu)\n",
                            &PathString, ExportDirectory->NumberOfNames, ExportSize);
                }
                }
            }
            else
            {
                DPRINT1("RWVERIFY: image %wZ has bad PE signature\n", &PathString);
            }
        }
        else
        {
            DPRINT1("RWVERIFY: image %wZ has bad MZ signature\n", &PathString);
        }
    }

    ZwUnmapViewOfSection(NtCurrentProcess(), BaseAddress);
    ZwClose(SectionHandle);
    ZwClose(FileHandle);
}

static
VOID
RwvVerifyFile(
    _In_ PCWSTR FullPath,
    _In_ PRWVERIFY_FILE File)
{
    UNICODE_STRING PathString;
    HANDLE BufferedHandle = NULL;
    HANDLE DirectHandle = NULL;
    FILE_STANDARD_INFORMATION StandardInfo;
    IO_STATUS_BLOCK IoStatusBlock;
    NTSTATUS Status;
    PVOID BufferedRaw, DirectRaw;
    PUCHAR Buffered, Direct;
    ULONG64 Size, Offset;
    ULONG64 HashBuffered = 0, HashDirect = 0;
    BOOLEAN Mismatch = FALSE;

    File->Attempts++;
    RtlInitUnicodeString(&PathString, FullPath);

    if (!File->BufferedUnsupported)
    {
        Status = RwvOpenFile(FullPath, FALSE, &BufferedHandle);
        if (!NT_SUCCESS(Status))
        {
            File->BufferedUnsupported = TRUE;
            DPRINT1("RWVERIFY: cannot open (cached) %wZ, status 0x%08lx\n", &PathString, Status);
        }
    }

    if (!File->DirectUnsupported)
    {
        Status = RwvOpenFile(FullPath, TRUE, &DirectHandle);
        if (!NT_SUCCESS(Status))
        {
            File->DirectUnsupported = TRUE;
            DPRINT1("RWVERIFY: cannot open (direct) %wZ, status 0x%08lx\n", &PathString, Status);
        }
    }

    if ((BufferedHandle == NULL) || (DirectHandle == NULL))
    {
        if (BufferedHandle) ZwClose(BufferedHandle);
        if (DirectHandle) ZwClose(DirectHandle);
        return;
    }

    Status = ZwQueryInformationFile(BufferedHandle,
                                    &IoStatusBlock,
                                    &StandardInfo,
                                    sizeof(StandardInfo),
                                    FileStandardInformation);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("RWVERIFY: query failed for %wZ, status 0x%08lx\n", &PathString, Status);
        ZwClose(BufferedHandle);
        ZwClose(DirectHandle);
        return;
    }

    Size = StandardInfo.EndOfFile.QuadPart;

    BufferedRaw = ExAllocatePoolWithTag(NonPagedPool,
                                        RWVERIFY_CHUNK_SIZE + RWVERIFY_ALIGNMENT,
                                        RWVERIFY_TAG);
    DirectRaw = ExAllocatePoolWithTag(NonPagedPool,
                                      RWVERIFY_CHUNK_SIZE + RWVERIFY_ALIGNMENT,
                                      RWVERIFY_TAG);
    if ((BufferedRaw == NULL) || (DirectRaw == NULL))
    {
        if (BufferedRaw) ExFreePoolWithTag(BufferedRaw, RWVERIFY_TAG);
        if (DirectRaw) ExFreePoolWithTag(DirectRaw, RWVERIFY_TAG);
        ZwClose(BufferedHandle);
        ZwClose(DirectHandle);
        return;
    }

    Buffered = (PUCHAR)(((ULONG_PTR)BufferedRaw + RWVERIFY_ALIGNMENT - 1) &
                        ~((ULONG_PTR)RWVERIFY_ALIGNMENT - 1));
    Direct = (PUCHAR)(((ULONG_PTR)DirectRaw + RWVERIFY_ALIGNMENT - 1) &
                      ~((ULONG_PTR)RWVERIFY_ALIGNMENT - 1));

    for (Offset = 0; Offset < Size; Offset += RWVERIFY_CHUNK_SIZE)
    {
        ULONG Remain = (ULONG)min(Size - Offset, RWVERIFY_CHUNK_SIZE);
        ULONG DirectLength = (Remain + RWVERIFY_ALIGNMENT - 1) & ~(RWVERIFY_ALIGNMENT - 1);
        ULONG i;
        ULONG FirstDiff = MAXULONG;

        Status = RwvReadChunk(BufferedHandle, Buffered, Offset, Remain);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("RWVERIFY: cached read failed for %wZ at 0x%I64x, status 0x%08lx\n",
                    &PathString, Offset, Status);
            Mismatch = TRUE;
            break;
        }

        Status = RwvReadChunk(DirectHandle, Direct, Offset, DirectLength);
        if (!NT_SUCCESS(Status))
        {
            File->DirectUnsupported = TRUE;
            DPRINT1("RWVERIFY: direct read failed for %wZ at 0x%I64x, status 0x%08lx\n",
                    &PathString, Offset, Status);
            break;
        }

        HashBuffered ^= RwvHash(Buffered, Remain);
        HashDirect ^= RwvHash(Direct, Remain);

        for (i = 0; i < Remain; ++i)
        {
            if (Buffered[i] != Direct[i])
            {
                FirstDiff = i;
                break;
            }
        }

        if (FirstDiff != MAXULONG)
        {
            File->Mismatches++;
            RwvTotalMismatches++;
            Mismatch = TRUE;

            DPRINT1("RWVERIFY: MISMATCH %wZ offset 0x%I64x+0x%lx size %I64u\n",
                    &PathString, Offset, FirstDiff, Size);
            DPRINT1("RWVERIFY: cached %02x %02x %02x %02x %02x %02x %02x %02x hash %I64x\n",
                    Buffered[FirstDiff], Buffered[(FirstDiff + 1) % Remain],
                    Buffered[(FirstDiff + 2) % Remain], Buffered[(FirstDiff + 3) % Remain],
                    Buffered[(FirstDiff + 4) % Remain], Buffered[(FirstDiff + 5) % Remain],
                    Buffered[(FirstDiff + 6) % Remain], Buffered[(FirstDiff + 7) % Remain],
                    HashBuffered);
            DPRINT1("RWVERIFY: direct %02x %02x %02x %02x %02x %02x %02x %02x hash %I64x\n",
                    Direct[FirstDiff], Direct[(FirstDiff + 1) % Remain],
                    Direct[(FirstDiff + 2) % Remain], Direct[(FirstDiff + 3) % Remain],
                    Direct[(FirstDiff + 4) % Remain], Direct[(FirstDiff + 5) % Remain],
                    Direct[(FirstDiff + 6) % Remain], Direct[(FirstDiff + 7) % Remain],
                    HashDirect);
            break;
        }
    }

    if (!Mismatch)
    {
        DPRINT1("RWVERIFY: pass %lu OK %wZ size %I64u hash %I64x\n",
                RwvPasses, &PathString, Size, HashBuffered);
    }

    ExFreePoolWithTag(BufferedRaw, RWVERIFY_TAG);
    ExFreePoolWithTag(DirectRaw, RWVERIFY_TAG);
    ZwClose(BufferedHandle);
    ZwClose(DirectHandle);
}

static
VOID
NTAPI
RwvThread(
    _In_ PVOID Context)
{
    WCHAR FullPath[300];
    LARGE_INTEGER Delay;
    ULONG i;

    UNREFERENCED_PARAMETER(Context);

    Delay.QuadPart = -RWVERIFY_INITIAL_DELAY;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);

    for (;;)
    {
        RwvPasses++;

        for (i = 0; i < RTL_NUMBER_OF(RwvFiles); ++i)
        {
            PRWVERIFY_FILE File = &RwvFiles[i];
            ULONG RootLength;
            ULONG PathLength;

            if ((NtSystemRoot.Buffer == NULL) ||
                (NtSystemRoot.Length >= sizeof(FullPath) - sizeof(WCHAR)))
            {
                continue;
            }

            /* NtSystemRoot is a DOS-style path (e.g. X:\reactos), prefix
             * it with the object manager DOS-devices directory. */
            RtlCopyMemory(FullPath, L"\\??\\", 4 * sizeof(WCHAR));
            RootLength = 4 * sizeof(WCHAR);

            if (RootLength + NtSystemRoot.Length >= sizeof(FullPath) - sizeof(WCHAR))
                continue;

            RtlCopyMemory((PUCHAR)FullPath + RootLength,
                          NtSystemRoot.Buffer,
                          NtSystemRoot.Length);
            RootLength += NtSystemRoot.Length;

            PathLength = (ULONG)wcslen(File->RelativePath) * sizeof(WCHAR);
            if (RootLength + PathLength + sizeof(WCHAR) > sizeof(FullPath))
                continue;

            RtlCopyMemory((PUCHAR)FullPath + RootLength,
                          File->RelativePath,
                          PathLength);
            FullPath[(RootLength + PathLength) / sizeof(WCHAR)] = UNICODE_NULL;

            RwvVerifyFile(FullPath, File);

            if (File->CheckImage)
                RwvVerifyMappedImage(FullPath, File);
        }

        if ((RwvPasses % 10) == 0)
        {
            DPRINT1("RWVERIFY: summary passes %lu mismatches %lu\n",
                    RwvPasses, RwvTotalMismatches);
        }

        Delay.QuadPart = -RWVERIFY_PERIOD;
        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    }
}

NTSTATUS
NTAPI
IoRwVerifyInitialize(
    VOID)
{
    HANDLE ThreadHandle;
    NTSTATUS Status;

    Status = PsCreateSystemThread(&ThreadHandle,
                                  THREAD_ALL_ACCESS,
                                  NULL,
                                  NULL,
                                  NULL,
                                  RwvThread,
                                  NULL);
    if (NT_SUCCESS(Status))
    {
        ZwClose(ThreadHandle);
    }
    else
    {
        DPRINT1("RWVERIFY: failed to create thread, status 0x%08lx\n", Status);
    }

    return Status;
}
