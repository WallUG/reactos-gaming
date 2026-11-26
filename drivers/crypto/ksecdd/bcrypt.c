/*
 * PROJECT:     ReactOS Kernel Security Support Provider Interface Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Kernel mode CNG primitives (BCrypt) exported by ksecdd
 */

#include "ksecdd.h"
#include <bcrypt.h>

#include <mbedtls/aes.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha512.h>

#define NDEBUG
#include <debug.h>

#define KSEC_BCRYPT_TAG       'cBsK'
#define KSEC_BCRYPT_ALG_MAGIC 0x474c414b
#define KSEC_BCRYPT_KEY_MAGIC 0x59454b4b
#define KSEC_AES_BLOCK        16
#define KSEC_RSA_EXPONENT     65537
#define KSEC_RSA_MAX_BITS     MBEDTLS_MPI_MAX_BITS

#ifndef BCRYPT_PROV_DISPATCH
#define BCRYPT_PROV_DISPATCH  0x00000001
#endif

typedef struct _KSEC_BCRYPT_ENTROPY_STATE
{
    UCHAR Seed[MBEDTLS_CTR_DRBG_ENTROPY_LEN];
    BOOLEAN Used;
} KSEC_BCRYPT_ENTROPY_STATE, *PKSEC_BCRYPT_ENTROPY_STATE;

typedef enum _KSEC_BCRYPT_ALG_ID
{
    KsecAlgAes,
    KsecAlgRsa,
    KsecAlgRng
} KSEC_BCRYPT_ALG_ID;

typedef enum _KSEC_BCRYPT_MODE
{
    KsecModeCbc,
    KsecModeEcb
} KSEC_BCRYPT_MODE;

typedef struct _KSEC_BCRYPT_ALG
{
    ULONG Magic;
    KSEC_BCRYPT_ALG_ID Id;
    KSEC_BCRYPT_MODE Mode;
} KSEC_BCRYPT_ALG, *PKSEC_BCRYPT_ALG;

typedef struct _KSEC_BCRYPT_KEY
{
    ULONG Magic;
    KSEC_BCRYPT_ALG_ID Id;
    BOOLEAN OwnsMemory;
    BOOLEAN Finalized;
    union
    {
        struct
        {
            KSEC_BCRYPT_MODE Mode;
            ULONG SecretLength;
            UCHAR Secret[32];
            mbedtls_aes_context Encrypt;
            mbedtls_aes_context Decrypt;
        } Aes;
        struct
        {
            ULONG Bits;
            KMUTEX Lock;
            mbedtls_rsa_context Context;
        } Rsa;
    } u;
} KSEC_BCRYPT_KEY, *PKSEC_BCRYPT_KEY;

static KGUARDED_MUTEX KsecBCryptRngLock;
static volatile LONG KsecBCryptRngSeeded;
static mbedtls_ctr_drbg_context KsecBCryptDrbg;
static volatile LONG KsecBCryptEntropyCounter;

void *
KsecMbedCalloc(size_t Count, size_t Size)
{
    PVOID Pointer;
    SIZE_T Total;

    if (Count == 0 || Size == 0)
        return NULL;
    if (Count > ((SIZE_T)-1) / Size)
        return NULL;

    Total = Count * Size;
    Pointer = ExAllocatePoolWithTag(NonPagedPool, Total, KSEC_BCRYPT_TAG);
    if (Pointer)
        RtlZeroMemory(Pointer, Total);
    return Pointer;
}

void
KsecMbedFree(void *Pointer)
{
    if (Pointer)
        ExFreePoolWithTag(Pointer, KSEC_BCRYPT_TAG);
}

static
NTSTATUS
KsecBCryptGatherSeed(
    _Out_writes_bytes_(Length) PUCHAR Output,
    _In_ SIZE_T Length)
{
    PKSEC_ENTROPY_DATA EntropyData;
    KSEC_MACHINE_SPECIFIC_COUNTERS Counters;
    UCHAR Digest[64];
    LARGE_INTEGER PerfCounter;
    LONG Seq;
    mbedtls_sha512_context Sha;
    SIZE_T Chunk;
    NTSTATUS Status = STATUS_SUCCESS;

    EntropyData = ExAllocatePoolWithTag(NonPagedPool, sizeof(*EntropyData), KSEC_BCRYPT_TAG);
    if (!EntropyData)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(EntropyData, sizeof(*EntropyData));
    if (KeGetCurrentIrql() == PASSIVE_LEVEL && !KeAreApcsDisabled())
    {
        KsecGatherEntropyData(EntropyData);
    }
    else
    {
        EntropyData->CurrentProcessId = PsGetCurrentProcessId();
        EntropyData->CurrentThreadId = PsGetCurrentThreadId();
        KeQueryTickCount(&EntropyData->TickCount);
        KeQuerySystemTime(&EntropyData->SystemTime);
        EntropyData->PerformanceCounter = KeQueryPerformanceCounter(&EntropyData->PerformanceFrequency);
        KsecReadMachineSpecificCounters(&EntropyData->MachineSpecificCounters);
        KsecGenRandom(EntropyData->EnvironmentHash, sizeof(EntropyData->EnvironmentHash));
    }

    while (Length > 0)
    {
        PerfCounter = KeQueryPerformanceCounter(NULL);
        RtlZeroMemory(&Counters, sizeof(Counters));
        KsecReadMachineSpecificCounters(&Counters);
        Seq = InterlockedIncrement(&KsecBCryptEntropyCounter);

        mbedtls_sha512_init(&Sha);
        if (mbedtls_sha512_starts_ret(&Sha, 0) != 0 ||
            mbedtls_sha512_update_ret(&Sha, (PUCHAR)&Seq, sizeof(Seq)) != 0 ||
            mbedtls_sha512_update_ret(&Sha, (PUCHAR)&PerfCounter, sizeof(PerfCounter)) != 0 ||
            mbedtls_sha512_update_ret(&Sha, (PUCHAR)&Counters, sizeof(Counters)) != 0 ||
            mbedtls_sha512_update_ret(&Sha, (PUCHAR)EntropyData, sizeof(*EntropyData)) != 0 ||
            mbedtls_sha512_finish_ret(&Sha, Digest) != 0)
        {
            mbedtls_sha512_free(&Sha);
            Status = STATUS_INTERNAL_ERROR;
            goto Cleanup;
        }
        mbedtls_sha512_free(&Sha);

        Chunk = min(Length, sizeof(Digest));
        RtlCopyMemory(Output, Digest, Chunk);
        Output += Chunk;
        Length -= Chunk;
    }

Cleanup:
    RtlSecureZeroMemory(Digest, sizeof(Digest));
    RtlSecureZeroMemory(&Counters, sizeof(Counters));
    RtlSecureZeroMemory(EntropyData, sizeof(*EntropyData));
    ExFreePoolWithTag(EntropyData, KSEC_BCRYPT_TAG);
    return Status;
}

static
int
KsecBCryptEntropyCallback(void *Context, unsigned char *Output, size_t Length)
{
    PKSEC_BCRYPT_ENTROPY_STATE State = Context;

    if (!State || State->Used || Length > sizeof(State->Seed))
        return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;

    if (Length > 0)
        RtlCopyMemory(Output, State->Seed, Length);
    State->Used = TRUE;
    RtlSecureZeroMemory(State->Seed, sizeof(State->Seed));
    return 0;
}

static
NTSTATUS
KsecBCryptRandom(
    _Out_writes_bytes_(Length) PUCHAR Buffer,
    _In_ SIZE_T Length,
    _In_ BOOLEAN UseEntropyInBuffer)
{
    static const UCHAR Personalization[] = "ReactOS Gaming ksecdd BCryptGenRandom";
    KSEC_BCRYPT_ENTROPY_STATE EntropyState;
    NTSTATUS Status = STATUS_SUCCESS;
    SIZE_T Chunk;
    SIZE_T Offset;

    if (InterlockedCompareExchange(&KsecBCryptRngSeeded, 0, 0) == 0)
    {
        Status = KsecBCryptGatherSeed(EntropyState.Seed, sizeof(EntropyState.Seed));
        if (!NT_SUCCESS(Status))
            return Status;
        EntropyState.Used = FALSE;

        KeAcquireGuardedMutex(&KsecBCryptRngLock);
        if (InterlockedCompareExchange(&KsecBCryptRngSeeded, 0, 0) == 0)
        {
            mbedtls_ctr_drbg_init(&KsecBCryptDrbg);
            if (mbedtls_ctr_drbg_seed(&KsecBCryptDrbg,
                                      KsecBCryptEntropyCallback,
                                      &EntropyState,
                                      Personalization,
                                      sizeof(Personalization) - 1) != 0)
            {
                mbedtls_ctr_drbg_free(&KsecBCryptDrbg);
                KeReleaseGuardedMutex(&KsecBCryptRngLock);
                RtlSecureZeroMemory(&EntropyState, sizeof(EntropyState));
                return STATUS_INTERNAL_ERROR;
            }
            KsecBCryptDrbg.p_entropy = NULL;
            InterlockedExchange(&KsecBCryptRngSeeded, 1);
        }
        KeReleaseGuardedMutex(&KsecBCryptRngLock);
        RtlSecureZeroMemory(&EntropyState, sizeof(EntropyState));
    }

    KeAcquireGuardedMutex(&KsecBCryptRngLock);

    if (UseEntropyInBuffer)
    {
        for (Offset = 0; Offset < Length; Offset += Chunk)
        {
            Chunk = min(Length - Offset, (SIZE_T)MBEDTLS_CTR_DRBG_MAX_INPUT);
            if (mbedtls_ctr_drbg_update_ret(&KsecBCryptDrbg, Buffer + Offset, Chunk) != 0)
            {
                Status = STATUS_INTERNAL_ERROR;
                goto Exit;
            }
        }
    }

    for (Offset = 0; Offset < Length; Offset += Chunk)
    {
        if (KsecBCryptDrbg.reseed_counter >= KsecBCryptDrbg.reseed_interval)
        {
            KeReleaseGuardedMutex(&KsecBCryptRngLock);
            Status = KsecBCryptGatherSeed(EntropyState.Seed, sizeof(EntropyState.Seed));
            if (!NT_SUCCESS(Status))
                return Status;
            EntropyState.Used = FALSE;

            KeAcquireGuardedMutex(&KsecBCryptRngLock);
            if (KsecBCryptDrbg.reseed_counter >= KsecBCryptDrbg.reseed_interval)
            {
                KsecBCryptDrbg.p_entropy = &EntropyState;
                if (mbedtls_ctr_drbg_reseed(&KsecBCryptDrbg, NULL, 0) != 0)
                {
                    KsecBCryptDrbg.p_entropy = NULL;
                    RtlSecureZeroMemory(&EntropyState, sizeof(EntropyState));
                    Status = STATUS_INTERNAL_ERROR;
                    goto Exit;
                }
                KsecBCryptDrbg.p_entropy = NULL;
            }
            RtlSecureZeroMemory(&EntropyState, sizeof(EntropyState));
        }

        Chunk = min(Length - Offset, (SIZE_T)MBEDTLS_CTR_DRBG_MAX_REQUEST);
        if (mbedtls_ctr_drbg_random(&KsecBCryptDrbg, Buffer + Offset, Chunk) != 0)
        {
            Status = STATUS_INTERNAL_ERROR;
            goto Exit;
        }
    }

Exit:
    KeReleaseGuardedMutex(&KsecBCryptRngLock);
    return Status;
}

static
int
KsecBCryptRngCallback(void *Context, unsigned char *Output, size_t Length)
{
    UNREFERENCED_PARAMETER(Context);

    if (!NT_SUCCESS(KsecBCryptRandom(Output, Length, FALSE)))
        return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
    return 0;
}

VOID
NTAPI
KsecInitializeBCrypt(VOID)
{
    KeInitializeGuardedMutex(&KsecBCryptRngLock);
    InterlockedExchange(&KsecBCryptRngSeeded, 0);
}

static
BOOLEAN
KsecBCryptIsNoMemoryError(int Error)
{
    int Neg;

    if (Error >= 0)
        return FALSE;

    Neg = -Error;
    return (Neg & 0x007F) == -MBEDTLS_ERR_MPI_ALLOC_FAILED ||
           (Neg & 0xFF80) == -MBEDTLS_ERR_MD_ALLOC_FAILED;
}

static
NTSTATUS
KsecBCryptMapError(int Error)
{
    if (Error == 0)
        return STATUS_SUCCESS;
    if (KsecBCryptIsNoMemoryError(Error))
        return STATUS_NO_MEMORY;
    return STATUS_INTERNAL_ERROR;
}

static
BOOLEAN
KsecBCryptIsValidHandle(PVOID Handle)
{
    if (!Handle)
        return FALSE;
    if (((ULONG_PTR)Handle & 1) != 0)
        return FALSE;
    if ((ULONG_PTR)Handle < (ULONG_PTR)MmSystemRangeStart)
        return FALSE;
    return TRUE;
}

static
PKSEC_BCRYPT_ALG
KsecBCryptGetAlg(BCRYPT_ALG_HANDLE Handle)
{
    PKSEC_BCRYPT_ALG Alg = Handle;

    if (!KsecBCryptIsValidHandle(Alg) || Alg->Magic != KSEC_BCRYPT_ALG_MAGIC)
        return NULL;
    return Alg;
}

static
PKSEC_BCRYPT_KEY
KsecBCryptGetKey(BCRYPT_KEY_HANDLE Handle)
{
    PKSEC_BCRYPT_KEY Key = Handle;

    if (!KsecBCryptIsValidHandle(Key) || Key->Magic != KSEC_BCRYPT_KEY_MAGIC)
        return NULL;
    return Key;
}

static
PCWSTR
KsecBCryptAlgName(KSEC_BCRYPT_ALG_ID Id)
{
    switch (Id)
    {
        case KsecAlgAes: return BCRYPT_AES_ALGORITHM;
        case KsecAlgRsa: return BCRYPT_RSA_ALGORITHM;
        default:         return BCRYPT_RNG_ALGORITHM;
    }
}

static
PCWSTR
KsecBCryptModeName(KSEC_BCRYPT_MODE Mode)
{
    return Mode == KsecModeEcb ? BCRYPT_CHAIN_MODE_ECB : BCRYPT_CHAIN_MODE_CBC;
}

static
NTSTATUS
KsecBCryptReturnProperty(
    _In_reads_bytes_(Size) const VOID *Value,
    _In_ ULONG Size,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength)
{
    *ResultLength = Size;
    if (!Output)
        return STATUS_SUCCESS;
    if (OutputLength < Size)
        return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(Output, Value, Size);
    return STATUS_SUCCESS;
}

static
NTSTATUS
KsecBCryptReturnString(
    _In_ PCWSTR Value,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength)
{
    return KsecBCryptReturnProperty(Value,
                                    (ULONG)((wcslen(Value) + 1) * sizeof(WCHAR)),
                                    Output,
                                    OutputLength,
                                    ResultLength);
}

static
NTSTATUS
KsecBCryptReturnUlong(
    _In_ ULONG Value,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength)
{
    return KsecBCryptReturnProperty(&Value, sizeof(Value), Output, OutputLength, ResultLength);
}

static
NTSTATUS
KsecBCryptParseMode(
    _In_reads_bytes_(InputLength) PUCHAR Input,
    _In_ ULONG InputLength,
    _Out_ KSEC_BCRYPT_MODE *Mode)
{
    PCWSTR Value = (PCWSTR)Input;
    SIZE_T Characters;
    SIZE_T Index;

    if (!Input || InputLength < sizeof(WCHAR))
        return STATUS_INVALID_PARAMETER;

    Characters = InputLength / sizeof(WCHAR);
    for (Index = 0; Index < Characters && Value[Index]; Index++);
    if (Index == Characters)
        return STATUS_INVALID_PARAMETER;

    if (!wcscmp(Value, BCRYPT_CHAIN_MODE_CBC))
    {
        *Mode = KsecModeCbc;
        return STATUS_SUCCESS;
    }
    if (!wcscmp(Value, BCRYPT_CHAIN_MODE_ECB))
    {
        *Mode = KsecModeEcb;
        return STATUS_SUCCESS;
    }
    if (!wcscmp(Value, BCRYPT_CHAIN_MODE_CFB) ||
        !wcscmp(Value, BCRYPT_CHAIN_MODE_CCM) ||
        !wcscmp(Value, BCRYPT_CHAIN_MODE_GCM))
    {
        return STATUS_NOT_SUPPORTED;
    }
    return STATUS_INVALID_PARAMETER;
}

NTSTATUS
WINAPI
BCryptOpenAlgorithmProvider(
    _Out_ BCRYPT_ALG_HANDLE *phAlgorithm,
    _In_ LPCWSTR pszAlgId,
    _In_opt_ LPCWSTR pszImplementation,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg;
    KSEC_BCRYPT_ALG_ID Id;

    if (!phAlgorithm || !pszAlgId)
        return STATUS_INVALID_PARAMETER;

    *phAlgorithm = NULL;

    if (dwFlags & ~(BCRYPT_PROV_DISPATCH | BCRYPT_ALG_HANDLE_HMAC_FLAG | BCRYPT_HASH_REUSABLE_FLAG))
        return STATUS_INVALID_PARAMETER;
    if (dwFlags != 0)
        return STATUS_NOT_SUPPORTED;

    if (pszImplementation && _wcsicmp(pszImplementation, MS_PRIMITIVE_PROVIDER))
        return STATUS_NOT_FOUND;

    if (!_wcsicmp(pszAlgId, BCRYPT_AES_ALGORITHM))
        Id = KsecAlgAes;
    else if (!_wcsicmp(pszAlgId, BCRYPT_RSA_ALGORITHM))
        Id = KsecAlgRsa;
    else if (!_wcsicmp(pszAlgId, BCRYPT_RNG_ALGORITHM))
        Id = KsecAlgRng;
    else
        return STATUS_NOT_FOUND;

    Alg = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Alg), KSEC_BCRYPT_TAG);
    if (!Alg)
        return STATUS_NO_MEMORY;

    Alg->Magic = KSEC_BCRYPT_ALG_MAGIC;
    Alg->Id = Id;
    Alg->Mode = KsecModeCbc;

    *phAlgorithm = Alg;
    return STATUS_SUCCESS;
}

NTSTATUS
WINAPI
BCryptCloseAlgorithmProvider(
    _Inout_ BCRYPT_ALG_HANDLE hAlgorithm,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg = KsecBCryptGetAlg(hAlgorithm);

    if (!Alg)
        return STATUS_INVALID_HANDLE;
    if (dwFlags != 0)
        return STATUS_INVALID_PARAMETER;

    Alg->Magic = 0;
    ExFreePoolWithTag(Alg, KSEC_BCRYPT_TAG);
    return STATUS_SUCCESS;
}

NTSTATUS
WINAPI
BCryptGenRandom(
    _In_opt_ BCRYPT_ALG_HANDLE hAlgorithm,
    _Inout_updates_bytes_all_(cbBuffer) PUCHAR pbBuffer,
    _In_ ULONG cbBuffer,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg;

    if (dwFlags & ~(BCRYPT_RNG_USE_ENTROPY_IN_BUFFER | BCRYPT_USE_SYSTEM_PREFERRED_RNG))
        return STATUS_INVALID_PARAMETER;

    if (dwFlags & BCRYPT_USE_SYSTEM_PREFERRED_RNG)
    {
        if (hAlgorithm)
            return STATUS_INVALID_PARAMETER;
    }
    else
    {
        Alg = KsecBCryptGetAlg(hAlgorithm);
        if (!Alg || Alg->Id != KsecAlgRng)
            return STATUS_INVALID_HANDLE;
    }

    if (!pbBuffer)
        return STATUS_INVALID_PARAMETER;
    if (cbBuffer == 0)
        return STATUS_SUCCESS;

    return KsecBCryptRandom(pbBuffer, cbBuffer, (dwFlags & BCRYPT_RNG_USE_ENTROPY_IN_BUFFER) != 0);
}

static
NTSTATUS
KsecBCryptGetAlgProperty(
    _In_ PKSEC_BCRYPT_ALG Alg,
    _In_ LPCWSTR Property,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength)
{
    BCRYPT_KEY_LENGTHS_STRUCT Lengths;

    if (!wcscmp(Property, BCRYPT_ALGORITHM_NAME))
        return KsecBCryptReturnString(KsecBCryptAlgName(Alg->Id), Output, OutputLength, ResultLength);

    if (Alg->Id == KsecAlgAes)
    {
        if (!wcscmp(Property, BCRYPT_OBJECT_LENGTH))
            return KsecBCryptReturnUlong(sizeof(KSEC_BCRYPT_KEY), Output, OutputLength, ResultLength);
        if (!wcscmp(Property, BCRYPT_BLOCK_LENGTH))
            return KsecBCryptReturnUlong(KSEC_AES_BLOCK, Output, OutputLength, ResultLength);
        if (!wcscmp(Property, BCRYPT_CHAINING_MODE))
            return KsecBCryptReturnString(KsecBCryptModeName(Alg->Mode), Output, OutputLength, ResultLength);
        if (!wcscmp(Property, BCRYPT_KEY_LENGTHS))
        {
            Lengths.dwMinLength = 128;
            Lengths.dwMaxLength = 256;
            Lengths.dwIncrement = 64;
            return KsecBCryptReturnProperty(&Lengths, sizeof(Lengths), Output, OutputLength, ResultLength);
        }
    }
    else if (Alg->Id == KsecAlgRsa)
    {
        if (!wcscmp(Property, BCRYPT_KEY_LENGTHS))
        {
            Lengths.dwMinLength = 512;
            Lengths.dwMaxLength = KSEC_RSA_MAX_BITS;
            Lengths.dwIncrement = 64;
            return KsecBCryptReturnProperty(&Lengths, sizeof(Lengths), Output, OutputLength, ResultLength);
        }
        if (!wcscmp(Property, BCRYPT_PADDING_SCHEMES))
        {
            return KsecBCryptReturnUlong(BCRYPT_SUPPORTED_PAD_PKCS1_ENC | BCRYPT_SUPPORTED_PAD_OAEP,
                                         Output, OutputLength, ResultLength);
        }
    }

    return STATUS_NOT_SUPPORTED;
}

static
NTSTATUS
KsecBCryptGetKeyProperty(
    _In_ PKSEC_BCRYPT_KEY Key,
    _In_ LPCWSTR Property,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength)
{
    if (!wcscmp(Property, BCRYPT_ALGORITHM_NAME))
        return KsecBCryptReturnString(KsecBCryptAlgName(Key->Id), Output, OutputLength, ResultLength);

    if (Key->Id == KsecAlgAes)
    {
        if (!wcscmp(Property, BCRYPT_BLOCK_LENGTH))
            return KsecBCryptReturnUlong(KSEC_AES_BLOCK, Output, OutputLength, ResultLength);
        if (!wcscmp(Property, BCRYPT_KEY_LENGTH) ||
            !wcscmp(Property, BCRYPT_KEY_STRENGTH))
            return KsecBCryptReturnUlong(Key->u.Aes.SecretLength * 8, Output, OutputLength, ResultLength);
        if (!wcscmp(Property, BCRYPT_CHAINING_MODE))
            return KsecBCryptReturnString(KsecBCryptModeName(Key->u.Aes.Mode), Output, OutputLength, ResultLength);
    }
    else if (Key->Id == KsecAlgRsa)
    {
        if (!wcscmp(Property, BCRYPT_KEY_LENGTH) ||
            !wcscmp(Property, BCRYPT_KEY_STRENGTH))
            return KsecBCryptReturnUlong(Key->u.Rsa.Bits, Output, OutputLength, ResultLength);
        if (!wcscmp(Property, BCRYPT_BLOCK_LENGTH))
            return KsecBCryptReturnUlong(Key->u.Rsa.Bits / 8, Output, OutputLength, ResultLength);
    }

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
WINAPI
BCryptGetProperty(
    _In_ BCRYPT_HANDLE hObject,
    _In_ LPCWSTR pszProperty,
    _Out_writes_bytes_to_opt_(cbOutput, *pcbResult) PUCHAR pbOutput,
    _In_ ULONG cbOutput,
    _Out_ ULONG *pcbResult,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg;
    PKSEC_BCRYPT_KEY Key;

    if (!pszProperty || !pcbResult)
        return STATUS_INVALID_PARAMETER;
    if (dwFlags != 0)
        return STATUS_INVALID_PARAMETER;

    Alg = KsecBCryptGetAlg(hObject);
    if (Alg)
        return KsecBCryptGetAlgProperty(Alg, pszProperty, pbOutput, cbOutput, pcbResult);

    Key = KsecBCryptGetKey(hObject);
    if (Key)
        return KsecBCryptGetKeyProperty(Key, pszProperty, pbOutput, cbOutput, pcbResult);

    return STATUS_INVALID_HANDLE;
}

NTSTATUS
WINAPI
BCryptSetProperty(
    _Inout_ BCRYPT_HANDLE hObject,
    _In_ LPCWSTR pszProperty,
    _In_reads_bytes_(cbInput) PUCHAR pbInput,
    _In_ ULONG cbInput,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg;
    PKSEC_BCRYPT_KEY Key;
    KSEC_BCRYPT_MODE Mode;
    NTSTATUS Status;

    if (!pszProperty || !pbInput)
        return STATUS_INVALID_PARAMETER;
    if (dwFlags != 0)
        return STATUS_INVALID_PARAMETER;

    Alg = KsecBCryptGetAlg(hObject);
    Key = Alg ? NULL : KsecBCryptGetKey(hObject);
    if (!Alg && !Key)
        return STATUS_INVALID_HANDLE;

    if (wcscmp(pszProperty, BCRYPT_CHAINING_MODE))
        return STATUS_NOT_SUPPORTED;

    if ((Alg && Alg->Id != KsecAlgAes) || (Key && Key->Id != KsecAlgAes))
        return STATUS_NOT_SUPPORTED;

    Status = KsecBCryptParseMode(pbInput, cbInput, &Mode);
    if (!NT_SUCCESS(Status))
        return Status;

    if (Alg)
        Alg->Mode = Mode;
    else
        Key->u.Aes.Mode = Mode;
    return STATUS_SUCCESS;
}

NTSTATUS
WINAPI
BCryptGenerateSymmetricKey(
    _Inout_ BCRYPT_ALG_HANDLE hAlgorithm,
    _Out_ BCRYPT_KEY_HANDLE *phKey,
    _Out_writes_bytes_all_opt_(cbKeyObject) PUCHAR pbKeyObject,
    _In_ ULONG cbKeyObject,
    _In_reads_bytes_(cbSecret) PUCHAR pbSecret,
    _In_ ULONG cbSecret,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg = KsecBCryptGetAlg(hAlgorithm);
    PKSEC_BCRYPT_KEY Key;
    BOOLEAN OwnsMemory;

    if (!Alg)
        return STATUS_INVALID_HANDLE;
    if (Alg->Id != KsecAlgAes)
        return STATUS_NOT_SUPPORTED;
    if (!phKey || !pbSecret || dwFlags != 0)
        return STATUS_INVALID_PARAMETER;
    if (cbSecret != 16 && cbSecret != 24 && cbSecret != 32)
        return STATUS_INVALID_PARAMETER;

    if (pbKeyObject)
    {
        if (!KsecBCryptIsValidHandle(pbKeyObject))
            return STATUS_INVALID_PARAMETER;
        if (cbKeyObject < sizeof(KSEC_BCRYPT_KEY))
            return STATUS_BUFFER_TOO_SMALL;
        Key = (PKSEC_BCRYPT_KEY)pbKeyObject;
        OwnsMemory = FALSE;
    }
    else
    {
        if (cbKeyObject != 0)
            return STATUS_INVALID_PARAMETER;
        Key = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Key), KSEC_BCRYPT_TAG);
        if (!Key)
            return STATUS_NO_MEMORY;
        OwnsMemory = TRUE;
    }

    RtlZeroMemory(Key, sizeof(*Key));
    Key->Id = KsecAlgAes;
    Key->OwnsMemory = OwnsMemory;
    Key->Finalized = TRUE;
    Key->u.Aes.Mode = Alg->Mode;
    Key->u.Aes.SecretLength = cbSecret;
    RtlCopyMemory(Key->u.Aes.Secret, pbSecret, cbSecret);

    mbedtls_aes_init(&Key->u.Aes.Encrypt);
    mbedtls_aes_init(&Key->u.Aes.Decrypt);
    if (mbedtls_aes_setkey_enc(&Key->u.Aes.Encrypt, pbSecret, cbSecret * 8) != 0 ||
        mbedtls_aes_setkey_dec(&Key->u.Aes.Decrypt, pbSecret, cbSecret * 8) != 0)
    {
        mbedtls_platform_zeroize(Key, sizeof(*Key));
        if (OwnsMemory)
            ExFreePoolWithTag(Key, KSEC_BCRYPT_TAG);
        return STATUS_INVALID_PARAMETER;
    }

    Key->Magic = KSEC_BCRYPT_KEY_MAGIC;
    *phKey = Key;
    return STATUS_SUCCESS;
}

NTSTATUS
WINAPI
BCryptGenerateKeyPair(
    _Inout_ BCRYPT_ALG_HANDLE hAlgorithm,
    _Out_ BCRYPT_KEY_HANDLE *phKey,
    _In_ ULONG dwLength,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_ALG Alg = KsecBCryptGetAlg(hAlgorithm);
    PKSEC_BCRYPT_KEY Key;

    if (!Alg)
        return STATUS_INVALID_HANDLE;
    if (Alg->Id != KsecAlgRsa)
        return STATUS_NOT_SUPPORTED;
    if (!phKey || dwFlags != 0)
        return STATUS_INVALID_PARAMETER;
    if (dwLength < 512 || dwLength > KSEC_RSA_MAX_BITS || (dwLength % 64) != 0)
        return STATUS_INVALID_PARAMETER;

    Key = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Key), KSEC_BCRYPT_TAG);
    if (!Key)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(Key, sizeof(*Key));
    Key->Id = KsecAlgRsa;
    Key->OwnsMemory = TRUE;
    Key->Finalized = FALSE;
    Key->u.Rsa.Bits = dwLength;
    KeInitializeMutex(&Key->u.Rsa.Lock, 0);
    mbedtls_rsa_init(&Key->u.Rsa.Context, MBEDTLS_RSA_PKCS_V15, 0);
    Key->Magic = KSEC_BCRYPT_KEY_MAGIC;

    *phKey = Key;
    return STATUS_SUCCESS;
}

NTSTATUS
WINAPI
BCryptFinalizeKeyPair(
    _Inout_ BCRYPT_KEY_HANDLE hKey,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_KEY Key = KsecBCryptGetKey(hKey);
    int Error;

    if (!Key || Key->Id != KsecAlgRsa)
        return STATUS_INVALID_HANDLE;
    if (dwFlags != 0)
        return STATUS_INVALID_PARAMETER;

    KeWaitForSingleObject(&Key->u.Rsa.Lock, Executive, KernelMode, FALSE, NULL);
    if (Key->Finalized)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_INVALID_HANDLE;
    }

    Error = mbedtls_rsa_gen_key(&Key->u.Rsa.Context,
                                KsecBCryptRngCallback,
                                NULL,
                                Key->u.Rsa.Bits,
                                KSEC_RSA_EXPONENT);
    if (Error == 0)
        Key->Finalized = TRUE;
    KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);

    if (Error != 0)
        DPRINT1("mbedtls_rsa_gen_key(%lu) failed: -0x%x\n", Key->u.Rsa.Bits, -Error);
    return KsecBCryptMapError(Error);
}

NTSTATUS
WINAPI
BCryptDestroyKey(
    _Inout_ BCRYPT_KEY_HANDLE hKey)
{
    PKSEC_BCRYPT_KEY Key = KsecBCryptGetKey(hKey);
    BOOLEAN OwnsMemory;

    if (!Key)
        return STATUS_INVALID_HANDLE;

    OwnsMemory = Key->OwnsMemory;
    if (Key->Id == KsecAlgAes)
    {
        mbedtls_aes_free(&Key->u.Aes.Encrypt);
        mbedtls_aes_free(&Key->u.Aes.Decrypt);
    }
    else
    {
        mbedtls_rsa_free(&Key->u.Rsa.Context);
    }

    mbedtls_platform_zeroize(Key, sizeof(*Key));
    if (OwnsMemory)
        ExFreePoolWithTag(Key, KSEC_BCRYPT_TAG);
    return STATUS_SUCCESS;
}

static
VOID
KsecBCryptXorBlock(PUCHAR Target, const UCHAR *Source)
{
    ULONG i;

    for (i = 0; i < KSEC_AES_BLOCK; i++)
        Target[i] ^= Source[i];
}

static
NTSTATUS
KsecBCryptAesEncrypt(
    _In_ PKSEC_BCRYPT_KEY Key,
    _In_reads_bytes_opt_(InputLength) PUCHAR Input,
    _In_ ULONG InputLength,
    _Inout_updates_bytes_opt_(IvLength) PUCHAR Iv,
    _In_ ULONG IvLength,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength,
    _In_ BOOLEAN Padding)
{
    UCHAR Chain[KSEC_AES_BLOCK];
    UCHAR Block[KSEC_AES_BLOCK];
    ULONG Needed;
    ULONG Offset;
    ULONG Remaining;

    if (!Padding && (InputLength % KSEC_AES_BLOCK) != 0)
        return STATUS_INVALID_BUFFER_SIZE;

    Needed = Padding ? (InputLength & ~(KSEC_AES_BLOCK - 1)) + KSEC_AES_BLOCK : InputLength;
    if (Needed < InputLength)
        return STATUS_INVALID_BUFFER_SIZE;

    *ResultLength = Needed;
    if (!Output)
        return STATUS_SUCCESS;
    if (OutputLength < Needed)
        return STATUS_BUFFER_TOO_SMALL;
    if (InputLength && !Input)
        return STATUS_INVALID_PARAMETER;

    if (Iv)
        RtlCopyMemory(Chain, Iv, KSEC_AES_BLOCK);
    else
        RtlZeroMemory(Chain, KSEC_AES_BLOCK);

    for (Offset = 0; Offset < Needed; Offset += KSEC_AES_BLOCK)
    {
        Remaining = InputLength - min(Offset, InputLength);
        if (Remaining >= KSEC_AES_BLOCK)
        {
            RtlCopyMemory(Block, Input + Offset, KSEC_AES_BLOCK);
        }
        else
        {
            if (Remaining > 0)
                RtlCopyMemory(Block, Input + Offset, Remaining);
            RtlFillMemory(Block + Remaining, KSEC_AES_BLOCK - Remaining, (UCHAR)(KSEC_AES_BLOCK - Remaining));
        }

        if (Key->u.Aes.Mode == KsecModeCbc)
            KsecBCryptXorBlock(Block, Chain);

        mbedtls_aes_crypt_ecb(&Key->u.Aes.Encrypt, MBEDTLS_AES_ENCRYPT, Block, Output + Offset);

        if (Key->u.Aes.Mode == KsecModeCbc)
            RtlCopyMemory(Chain, Output + Offset, KSEC_AES_BLOCK);
    }

    if (Iv && Key->u.Aes.Mode == KsecModeCbc)
        RtlCopyMemory(Iv, Chain, KSEC_AES_BLOCK);

    mbedtls_platform_zeroize(Block, sizeof(Block));
    return STATUS_SUCCESS;
}

static
VOID
KsecBCryptAesDecryptBlock(
    _In_ PKSEC_BCRYPT_KEY Key,
    _In_reads_bytes_(KSEC_AES_BLOCK) const UCHAR *Cipher,
    _In_reads_bytes_(KSEC_AES_BLOCK) const UCHAR *Chain,
    _Out_writes_bytes_(KSEC_AES_BLOCK) PUCHAR Plain)
{
    mbedtls_aes_crypt_ecb(&Key->u.Aes.Decrypt, MBEDTLS_AES_DECRYPT, Cipher, Plain);
    if (Key->u.Aes.Mode == KsecModeCbc)
        KsecBCryptXorBlock(Plain, Chain);
}

static
NTSTATUS
KsecBCryptAesDecrypt(
    _In_ PKSEC_BCRYPT_KEY Key,
    _In_reads_bytes_opt_(InputLength) PUCHAR Input,
    _In_ ULONG InputLength,
    _Inout_updates_bytes_opt_(IvLength) PUCHAR Iv,
    _In_ ULONG IvLength,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength,
    _In_ BOOLEAN Padding)
{
    UCHAR Chain[KSEC_AES_BLOCK];
    UCHAR LastChain[KSEC_AES_BLOCK];
    UCHAR Cipher[KSEC_AES_BLOCK];
    UCHAR Last[KSEC_AES_BLOCK];
    ULONG Offset;
    ULONG LastOffset;
    ULONG PadLength = 0;
    ULONG Result;
    ULONG i;

    if ((InputLength % KSEC_AES_BLOCK) != 0)
        return STATUS_INVALID_BUFFER_SIZE;
    if (Padding && InputLength == 0)
        return STATUS_INVALID_BUFFER_SIZE;

    if (!Output)
    {
        *ResultLength = InputLength;
        return STATUS_SUCCESS;
    }
    if (InputLength && !Input)
        return STATUS_INVALID_PARAMETER;

    if (Iv)
        RtlCopyMemory(Chain, Iv, KSEC_AES_BLOCK);
    else
        RtlZeroMemory(Chain, KSEC_AES_BLOCK);

    Result = InputLength;
    if (Padding)
    {
        LastOffset = InputLength - KSEC_AES_BLOCK;
        if (LastOffset)
            RtlCopyMemory(LastChain, Input + LastOffset - KSEC_AES_BLOCK, KSEC_AES_BLOCK);
        else
            RtlCopyMemory(LastChain, Chain, KSEC_AES_BLOCK);

        KsecBCryptAesDecryptBlock(Key, Input + LastOffset, LastChain, Last);
        PadLength = Last[KSEC_AES_BLOCK - 1];
        if (PadLength == 0 || PadLength > KSEC_AES_BLOCK)
        {
            mbedtls_platform_zeroize(Last, sizeof(Last));
            return STATUS_DATA_ERROR;
        }
        for (i = KSEC_AES_BLOCK - PadLength; i < KSEC_AES_BLOCK; i++)
        {
            if (Last[i] != PadLength)
            {
                mbedtls_platform_zeroize(Last, sizeof(Last));
                return STATUS_DATA_ERROR;
            }
        }
        Result = InputLength - PadLength;
    }

    *ResultLength = Result;
    if (OutputLength < Result)
    {
        mbedtls_platform_zeroize(Last, sizeof(Last));
        return STATUS_BUFFER_TOO_SMALL;
    }

    for (Offset = 0; Offset < InputLength; Offset += KSEC_AES_BLOCK)
    {
        RtlCopyMemory(Cipher, Input + Offset, KSEC_AES_BLOCK);
        if (Padding && Offset == InputLength - KSEC_AES_BLOCK)
        {
            if (KSEC_AES_BLOCK - PadLength > 0)
                RtlCopyMemory(Output + Offset, Last, KSEC_AES_BLOCK - PadLength);
        }
        else
        {
            KsecBCryptAesDecryptBlock(Key, Cipher, Chain, Output + Offset);
        }
        if (Key->u.Aes.Mode == KsecModeCbc)
            RtlCopyMemory(Chain, Cipher, KSEC_AES_BLOCK);
    }

    if (Iv && Key->u.Aes.Mode == KsecModeCbc)
        RtlCopyMemory(Iv, Chain, KSEC_AES_BLOCK);

    mbedtls_platform_zeroize(Last, sizeof(Last));
    return STATUS_SUCCESS;
}

static
NTSTATUS
KsecBCryptOaepHash(
    _In_opt_ VOID *PaddingInfo,
    _Out_ mbedtls_md_type_t *Hash,
    _Out_ PUCHAR *Label,
    _Out_ SIZE_T *LabelLength)
{
    BCRYPT_OAEP_PADDING_INFO *Info = PaddingInfo;

    if (!Info || !Info->pszAlgId)
        return STATUS_INVALID_PARAMETER;
    if (Info->cbLabel != 0 && !Info->pbLabel)
        return STATUS_INVALID_PARAMETER;

    if (!_wcsicmp(Info->pszAlgId, BCRYPT_SHA1_ALGORITHM))
        *Hash = MBEDTLS_MD_SHA1;
    else if (!_wcsicmp(Info->pszAlgId, BCRYPT_SHA256_ALGORITHM))
        *Hash = MBEDTLS_MD_SHA256;
    else if (!_wcsicmp(Info->pszAlgId, BCRYPT_SHA384_ALGORITHM))
        *Hash = MBEDTLS_MD_SHA384;
    else if (!_wcsicmp(Info->pszAlgId, BCRYPT_SHA512_ALGORITHM))
        *Hash = MBEDTLS_MD_SHA512;
    else
        return STATUS_NOT_SUPPORTED;

    *Label = Info->pbLabel;
    *LabelLength = Info->cbLabel;
    return STATUS_SUCCESS;
}

static
NTSTATUS
KsecBCryptRsaCrypt(
    _In_ PKSEC_BCRYPT_KEY Key,
    _In_ BOOLEAN Encrypt,
    _In_reads_bytes_opt_(InputLength) PUCHAR Input,
    _In_ ULONG InputLength,
    _In_opt_ VOID *PaddingInfo,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength,
    _In_ ULONG Flags)
{
    static const UCHAR EmptyByte = 0;
    mbedtls_rsa_context *Rsa = &Key->u.Rsa.Context;
    mbedtls_md_type_t Hash = MBEDTLS_MD_NONE;
    PUCHAR Label = NULL;
    SIZE_T LabelLength = 0;
    PUCHAR Temp = NULL;
    const UCHAR *SafeInput;
    const UCHAR *SafeLabel;
    SIZE_T KeyBytes;
    size_t Plain = 0;
    NTSTATUS Status;
    int Error;

    if (Flags != BCRYPT_PAD_NONE && Flags != BCRYPT_PAD_PKCS1 && Flags != BCRYPT_PAD_OAEP)
        return STATUS_INVALID_PARAMETER;
    if (InputLength && !Input)
        return STATUS_INVALID_PARAMETER;

    if (Flags == BCRYPT_PAD_OAEP)
    {
        Status = KsecBCryptOaepHash(PaddingInfo, &Hash, &Label, &LabelLength);
        if (!NT_SUCCESS(Status))
            return Status;
    }

    SafeInput = Input ? Input : &EmptyByte;
    SafeLabel = Label ? Label : &EmptyByte;

    KeWaitForSingleObject(&Key->u.Rsa.Lock, Executive, KernelMode, FALSE, NULL);
    if (!Key->Finalized)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_INVALID_HANDLE;
    }

    KeyBytes = mbedtls_rsa_get_len(Rsa);

    if (Encrypt && !Output)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        *ResultLength = (ULONG)KeyBytes;
        return STATUS_SUCCESS;
    }
    if (Encrypt && OutputLength < KeyBytes)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        *ResultLength = (ULONG)KeyBytes;
        return STATUS_BUFFER_TOO_SMALL;
    }
    if (Flags == BCRYPT_PAD_NONE && InputLength != KeyBytes)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_INVALID_PARAMETER;
    }
    if (InputLength > KeyBytes)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_INVALID_PARAMETER;
    }
    if (!Encrypt && InputLength != KeyBytes)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_INVALID_PARAMETER;
    }

    Temp = ExAllocatePoolWithTag(NonPagedPool, KeyBytes, KSEC_BCRYPT_TAG);
    if (!Temp)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_NO_MEMORY;
    }

    if (Flags == BCRYPT_PAD_OAEP)
        mbedtls_rsa_set_padding(Rsa, MBEDTLS_RSA_PKCS_V21, Hash);
    else
        mbedtls_rsa_set_padding(Rsa, MBEDTLS_RSA_PKCS_V15, MBEDTLS_MD_NONE);

    if (Encrypt)
    {
        if (Flags == BCRYPT_PAD_NONE)
            Error = mbedtls_rsa_public(Rsa, SafeInput, Temp);
        else if (Flags == BCRYPT_PAD_PKCS1)
            Error = mbedtls_rsa_rsaes_pkcs1_v15_encrypt(Rsa, KsecBCryptRngCallback, NULL,
                                                        MBEDTLS_RSA_PUBLIC, InputLength, SafeInput, Temp);
        else
            Error = mbedtls_rsa_rsaes_oaep_encrypt(Rsa, KsecBCryptRngCallback, NULL,
                                                   MBEDTLS_RSA_PUBLIC, SafeLabel, LabelLength,
                                                   InputLength, SafeInput, Temp);
        Plain = KeyBytes;
    }
    else
    {
        if (Flags == BCRYPT_PAD_NONE)
        {
            Error = mbedtls_rsa_private(Rsa, KsecBCryptRngCallback, NULL, SafeInput, Temp);
            Plain = KeyBytes;
        }
        else if (Flags == BCRYPT_PAD_PKCS1)
        {
            Error = mbedtls_rsa_rsaes_pkcs1_v15_decrypt(Rsa, KsecBCryptRngCallback, NULL,
                                                        MBEDTLS_RSA_PRIVATE, &Plain, SafeInput,
                                                        Temp, KeyBytes);
        }
        else
        {
            Error = mbedtls_rsa_rsaes_oaep_decrypt(Rsa, KsecBCryptRngCallback, NULL,
                                                   MBEDTLS_RSA_PRIVATE, SafeLabel, LabelLength,
                                                   &Plain, SafeInput, Temp, KeyBytes);
        }
    }
    KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);

    if (Error != 0)
    {
        Status = KsecBCryptIsNoMemoryError(Error) ? STATUS_NO_MEMORY : STATUS_INVALID_PARAMETER;
        goto Exit;
    }

    *ResultLength = (ULONG)Plain;
    if (!Output)
    {
        Status = STATUS_SUCCESS;
        goto Exit;
    }
    if (OutputLength < Plain)
    {
        Status = STATUS_BUFFER_TOO_SMALL;
        goto Exit;
    }

    if (Plain > 0)
        RtlCopyMemory(Output, Temp, Plain);
    Status = STATUS_SUCCESS;

Exit:
    RtlSecureZeroMemory(Temp, KeyBytes);
    ExFreePoolWithTag(Temp, KSEC_BCRYPT_TAG);
    return Status;
}

static
NTSTATUS
KsecBCryptCrypt(
    _In_ BOOLEAN Encrypt,
    _Inout_ BCRYPT_KEY_HANDLE hKey,
    _In_reads_bytes_opt_(cbInput) PUCHAR pbInput,
    _In_ ULONG cbInput,
    _In_opt_ VOID *pPaddingInfo,
    _Inout_updates_bytes_opt_(cbIV) PUCHAR pbIV,
    _In_ ULONG cbIV,
    _Out_writes_bytes_to_opt_(cbOutput, *pcbResult) PUCHAR pbOutput,
    _In_ ULONG cbOutput,
    _Out_ ULONG *pcbResult,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_KEY Key = KsecBCryptGetKey(hKey);

    if (!Key)
        return STATUS_INVALID_HANDLE;
    if (!pcbResult)
        return STATUS_INVALID_PARAMETER;

    if (Key->Id == KsecAlgRsa)
    {
        if (pbIV || cbIV != 0)
            return STATUS_INVALID_PARAMETER;
        return KsecBCryptRsaCrypt(Key, Encrypt, pbInput, cbInput, pPaddingInfo,
                                  pbOutput, cbOutput, pcbResult, dwFlags);
    }

    if (pPaddingInfo)
        return STATUS_INVALID_PARAMETER;
    if (dwFlags & ~BCRYPT_BLOCK_PADDING)
        return STATUS_INVALID_PARAMETER;
    if (!pbIV && cbIV != 0)
        return STATUS_INVALID_PARAMETER;
    if (pbIV && Key->u.Aes.Mode == KsecModeEcb)
        return STATUS_INVALID_PARAMETER;
    if (pbIV && cbIV != KSEC_AES_BLOCK)
        return STATUS_INVALID_PARAMETER;

    if (Encrypt)
        return KsecBCryptAesEncrypt(Key, pbInput, cbInput, pbIV, cbIV, pbOutput, cbOutput,
                                    pcbResult, (dwFlags & BCRYPT_BLOCK_PADDING) != 0);
    return KsecBCryptAesDecrypt(Key, pbInput, cbInput, pbIV, cbIV, pbOutput, cbOutput,
                                pcbResult, (dwFlags & BCRYPT_BLOCK_PADDING) != 0);
}

NTSTATUS
WINAPI
BCryptEncrypt(
    _Inout_ BCRYPT_KEY_HANDLE hKey,
    _In_reads_bytes_opt_(cbInput) PUCHAR pbInput,
    _In_ ULONG cbInput,
    _In_opt_ VOID *pPaddingInfo,
    _Inout_updates_bytes_opt_(cbIV) PUCHAR pbIV,
    _In_ ULONG cbIV,
    _Out_writes_bytes_to_opt_(cbOutput, *pcbResult) PUCHAR pbOutput,
    _In_ ULONG cbOutput,
    _Out_ ULONG *pcbResult,
    _In_ ULONG dwFlags)
{
    return KsecBCryptCrypt(TRUE, hKey, pbInput, cbInput, pPaddingInfo, pbIV, cbIV,
                           pbOutput, cbOutput, pcbResult, dwFlags);
}

NTSTATUS
WINAPI
BCryptDecrypt(
    _Inout_ BCRYPT_KEY_HANDLE hKey,
    _In_reads_bytes_opt_(cbInput) PUCHAR pbInput,
    _In_ ULONG cbInput,
    _In_opt_ VOID *pPaddingInfo,
    _Inout_updates_bytes_opt_(cbIV) PUCHAR pbIV,
    _In_ ULONG cbIV,
    _Out_writes_bytes_to_opt_(cbOutput, *pcbResult) PUCHAR pbOutput,
    _In_ ULONG cbOutput,
    _Out_ ULONG *pcbResult,
    _In_ ULONG dwFlags)
{
    return KsecBCryptCrypt(FALSE, hKey, pbInput, cbInput, pPaddingInfo, pbIV, cbIV,
                           pbOutput, cbOutput, pcbResult, dwFlags);
}

static
NTSTATUS
KsecBCryptWriteMpi(
    _In_ const mbedtls_mpi *Value,
    _In_ SIZE_T Length,
    _Inout_ PUCHAR *Cursor)
{
    if (mbedtls_mpi_write_binary(Value, *Cursor, Length) != 0)
        return STATUS_INTERNAL_ERROR;
    *Cursor += Length;
    return STATUS_SUCCESS;
}

static
NTSTATUS
KsecBCryptExportRsa(
    _In_ PKSEC_BCRYPT_KEY Key,
    _In_ LPCWSTR BlobType,
    _Out_writes_bytes_to_opt_(OutputLength, *ResultLength) PUCHAR Output,
    _In_ ULONG OutputLength,
    _Out_ ULONG *ResultLength)
{
    mbedtls_rsa_context *Rsa = &Key->u.Rsa.Context;
    BCRYPT_RSAKEY_BLOB Header;
    ULONG Magic;
    SIZE_T Needed;
    PUCHAR Cursor;
    NTSTATUS Status;

    if (!wcscmp(BlobType, BCRYPT_RSAPUBLIC_BLOB) || !wcscmp(BlobType, BCRYPT_PUBLIC_KEY_BLOB))
        Magic = BCRYPT_RSAPUBLIC_MAGIC;
    else if (!wcscmp(BlobType, BCRYPT_RSAPRIVATE_BLOB) || !wcscmp(BlobType, BCRYPT_PRIVATE_KEY_BLOB))
        Magic = BCRYPT_RSAPRIVATE_MAGIC;
    else if (!wcscmp(BlobType, BCRYPT_RSAFULLPRIVATE_BLOB))
        Magic = BCRYPT_RSAFULLPRIVATE_MAGIC;
    else
        return STATUS_NOT_SUPPORTED;

    KeWaitForSingleObject(&Key->u.Rsa.Lock, Executive, KernelMode, FALSE, NULL);
    if (!Key->Finalized)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_INVALID_HANDLE;
    }

    Header.Magic = Magic;
    Header.BitLength = Key->u.Rsa.Bits;
    Header.cbPublicExp = (ULONG)mbedtls_mpi_size(&Rsa->E);
    Header.cbModulus = (ULONG)mbedtls_rsa_get_len(Rsa);
    Header.cbPrime1 = 0;
    Header.cbPrime2 = 0;
    Needed = sizeof(Header) + Header.cbPublicExp + Header.cbModulus;

    if (Magic != BCRYPT_RSAPUBLIC_MAGIC)
    {
        Header.cbPrime1 = (ULONG)mbedtls_mpi_size(&Rsa->P);
        Header.cbPrime2 = (ULONG)mbedtls_mpi_size(&Rsa->Q);
        Needed += Header.cbPrime1 + Header.cbPrime2;
    }
    if (Magic == BCRYPT_RSAFULLPRIVATE_MAGIC)
        Needed += Header.cbPrime1 + Header.cbPrime2 + Header.cbPrime1 + Header.cbModulus;

    *ResultLength = (ULONG)Needed;
    if (!Output)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_SUCCESS;
    }
    if (OutputLength < Needed)
    {
        KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);
        return STATUS_BUFFER_TOO_SMALL;
    }

    RtlCopyMemory(Output, &Header, sizeof(Header));
    Cursor = Output + sizeof(Header);

    Status = KsecBCryptWriteMpi(&Rsa->E, Header.cbPublicExp, &Cursor);
    if (NT_SUCCESS(Status))
        Status = KsecBCryptWriteMpi(&Rsa->N, Header.cbModulus, &Cursor);
    if (NT_SUCCESS(Status) && Magic != BCRYPT_RSAPUBLIC_MAGIC)
    {
        Status = KsecBCryptWriteMpi(&Rsa->P, Header.cbPrime1, &Cursor);
        if (NT_SUCCESS(Status))
            Status = KsecBCryptWriteMpi(&Rsa->Q, Header.cbPrime2, &Cursor);
    }
    if (NT_SUCCESS(Status) && Magic == BCRYPT_RSAFULLPRIVATE_MAGIC)
    {
        Status = KsecBCryptWriteMpi(&Rsa->DP, Header.cbPrime1, &Cursor);
        if (NT_SUCCESS(Status))
            Status = KsecBCryptWriteMpi(&Rsa->DQ, Header.cbPrime2, &Cursor);
        if (NT_SUCCESS(Status))
            Status = KsecBCryptWriteMpi(&Rsa->QP, Header.cbPrime1, &Cursor);
        if (NT_SUCCESS(Status))
            Status = KsecBCryptWriteMpi(&Rsa->D, Header.cbModulus, &Cursor);
    }
    KeReleaseMutex(&Key->u.Rsa.Lock, FALSE);

    return Status;
}

NTSTATUS
WINAPI
BCryptExportKey(
    _In_ BCRYPT_KEY_HANDLE hKey,
    _In_opt_ BCRYPT_KEY_HANDLE hExportKey,
    _In_ LPCWSTR pszBlobType,
    _Out_writes_bytes_to_opt_(cbOutput, *pcbResult) PUCHAR pbOutput,
    _In_ ULONG cbOutput,
    _Out_ ULONG *pcbResult,
    _In_ ULONG dwFlags)
{
    PKSEC_BCRYPT_KEY Key = KsecBCryptGetKey(hKey);
    BCRYPT_KEY_DATA_BLOB_HEADER Header;
    ULONG Needed;

    if (!Key)
        return STATUS_INVALID_HANDLE;
    if (!pszBlobType || !pcbResult || dwFlags != 0)
        return STATUS_INVALID_PARAMETER;
    if (hExportKey)
        return STATUS_NOT_SUPPORTED;

    if (Key->Id == KsecAlgRsa)
        return KsecBCryptExportRsa(Key, pszBlobType, pbOutput, cbOutput, pcbResult);

    if (wcscmp(pszBlobType, BCRYPT_KEY_DATA_BLOB))
        return STATUS_NOT_SUPPORTED;

    Needed = sizeof(Header) + Key->u.Aes.SecretLength;
    *pcbResult = Needed;
    if (!pbOutput)
        return STATUS_SUCCESS;
    if (cbOutput < Needed)
        return STATUS_BUFFER_TOO_SMALL;

    Header.dwMagic = BCRYPT_KEY_DATA_BLOB_MAGIC;
    Header.dwVersion = BCRYPT_KEY_DATA_BLOB_VERSION1;
    Header.cbKeyData = Key->u.Aes.SecretLength;
    RtlCopyMemory(pbOutput, &Header, sizeof(Header));
    RtlCopyMemory(pbOutput + sizeof(Header), Key->u.Aes.Secret, Key->u.Aes.SecretLength);
    return STATUS_SUCCESS;
}
