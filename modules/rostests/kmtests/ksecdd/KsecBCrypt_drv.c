/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the kernel mode CNG (BCrypt) exports of ksecdd.sys
 */

#include <kmt_test.h>
#include <bcrypt.h>

#define ok_eq_status(value, expected) ok_eq_print(value, expected, "0x%lx")

static const UCHAR AesKey[16] =
    { 0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c };
static const UCHAR AesIv[16] =
    { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f };
static const UCHAR AesPlain[32] =
    { 0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
      0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51 };
static const UCHAR AesCbcCipher[32] =
    { 0x76, 0x49, 0xab, 0xac, 0x81, 0x19, 0xb2, 0x46, 0xce, 0xe9, 0x8e, 0x9b, 0x12, 0xe9, 0x19, 0x7d,
      0x50, 0x86, 0xcb, 0x9b, 0x50, 0x72, 0x19, 0xee, 0x95, 0xdb, 0x11, 0x3a, 0x91, 0x76, 0x78, 0xb2 };
static const UCHAR AesEcbCipher[16] =
    { 0x3a, 0xd7, 0x7b, 0xb4, 0x0d, 0x7a, 0x36, 0x60, 0xa8, 0x9e, 0xca, 0xf3, 0x24, 0x66, 0xef, 0x97 };

static
VOID
TestRealtekSequence(VOID)
{
    BCRYPT_ALG_HANDLE Rsa = NULL, Aes = NULL, Rng = NULL;
    BCRYPT_KEY_HANDLE RsaKey = NULL, AesKeyHandle = NULL;
    ULONG ObjectLength = 0, BlockLength = 0, Result = 0;
    PUCHAR KeyObject;
    UCHAR Secret[16];
    NTSTATUS Status;

    Status = BCryptOpenAlgorithmProvider(&Rsa, BCRYPT_RSA_ALGORITHM, NULL, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;
    Status = BCryptGenerateKeyPair(Rsa, &RsaKey, 1024, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptFinalizeKeyPair(RsaKey, 0);
    ok_eq_status(Status, STATUS_SUCCESS);

    Status = BCryptOpenAlgorithmProvider(&Aes, BCRYPT_AES_ALGORITHM, NULL, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptGetProperty(Aes, BCRYPT_OBJECT_LENGTH, (PUCHAR)&ObjectLength, sizeof(ObjectLength), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, (ULONG)sizeof(ULONG));
    ok(ObjectLength > 0, "ObjectLength = %lu\n", ObjectLength);
    Status = BCryptGetProperty(Aes, BCRYPT_BLOCK_LENGTH, (PUCHAR)&BlockLength, sizeof(BlockLength), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(BlockLength, 16UL);
    Status = BCryptSetProperty(Aes, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC, 0x20, 0);
    ok_eq_status(Status, STATUS_SUCCESS);

    Status = BCryptOpenAlgorithmProvider(&Rng, BCRYPT_RNG_ALGORITHM, NULL, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptGenRandom(Rng, Secret, sizeof(Secret), 0);
    ok_eq_status(Status, STATUS_SUCCESS);

    KeyObject = ExAllocatePoolWithTag(NonPagedPool, ObjectLength, 'tseT');
    ok(KeyObject != NULL, "no memory\n");
    if (KeyObject)
    {
        Status = BCryptGenerateSymmetricKey(Aes, &AesKeyHandle, KeyObject, ObjectLength, Secret, sizeof(Secret), 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        ok_eq_pointer(AesKeyHandle, (BCRYPT_KEY_HANDLE)KeyObject);
        Status = BCryptDestroyKey(AesKeyHandle);
        ok_eq_status(Status, STATUS_SUCCESS);
        Status = BCryptGenerateSymmetricKey(Aes, &AesKeyHandle, KeyObject, ObjectLength - 1, Secret, sizeof(Secret), 0);
        ok_eq_status(Status, STATUS_BUFFER_TOO_SMALL);
        Status = BCryptGenerateSymmetricKey(Aes, &AesKeyHandle, KeyObject, 0, Secret, sizeof(Secret), 0);
        ok_eq_status(Status, STATUS_BUFFER_TOO_SMALL);
        Status = BCryptGenerateSymmetricKey(Aes, &AesKeyHandle, KeyObject, ObjectLength, Secret, sizeof(Secret), 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        Status = BCryptDestroyKey(AesKeyHandle);
        ok_eq_status(Status, STATUS_SUCCESS);
        ExFreePoolWithTag(KeyObject, 'tseT');
    }

    Status = BCryptDestroyKey(RsaKey);

    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptCloseAlgorithmProvider(Rng, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptCloseAlgorithmProvider(Aes, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptCloseAlgorithmProvider(Rsa, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
}

static
VOID
TestAes(VOID)
{
    BCRYPT_ALG_HANDLE Aes = NULL;
    BCRYPT_KEY_HANDLE Key = NULL;
    UCHAR Iv[16];
    UCHAR Output[48];
    UCHAR Decrypted[48];
    UCHAR Blob[sizeof(BCRYPT_KEY_DATA_BLOB_HEADER) + 16];
    WCHAR Mode[32];
    ULONG Result = 0;
    NTSTATUS Status;

    Status = BCryptOpenAlgorithmProvider(&Aes, BCRYPT_AES_ALGORITHM, MS_PRIMITIVE_PROVIDER, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;

    Status = BCryptGetProperty(Aes, BCRYPT_CHAINING_MODE, (PUCHAR)Mode, sizeof(Mode), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok(!wcscmp(Mode, BCRYPT_CHAIN_MODE_CBC), "default mode %S\n", Mode);

    Status = BCryptGenerateSymmetricKey(Aes, &Key, NULL, 0, (PUCHAR)AesKey, 15, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptGenerateSymmetricKey(Aes, &Key, NULL, 16, (PUCHAR)AesKey, sizeof(AesKey), 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptGenerateSymmetricKey(Aes, &Key, NULL, 0, (PUCHAR)AesKey, sizeof(AesKey), 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Close;

    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, NULL, NULL, 16, Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptDecrypt(Key, (PUCHAR)AesCbcCipher, 16, NULL, NULL, 16, Decrypted, sizeof(Decrypted), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, (VOID *)Iv, NULL, 0, Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptEncrypt(Key, NULL, 0, NULL, Iv, sizeof(Iv), Output, sizeof(Output), &Result, BCRYPT_BLOCK_PADDING);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 16UL);
    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptDecrypt(Key, Output, 16, NULL, Iv, sizeof(Iv), Decrypted, sizeof(Decrypted), &Result, BCRYPT_BLOCK_PADDING);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 0UL);

    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, sizeof(AesPlain), NULL, Iv, sizeof(Iv), NULL, 0, &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 32UL);
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, sizeof(AesPlain), NULL, Iv, sizeof(Iv), Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 32UL);
    ok(RtlCompareMemory(Output, AesCbcCipher, 32) == 32, "AES-128-CBC vector SP800-38A F.2.1 mismatch\n");
    ok(RtlCompareMemory(Iv, AesCbcCipher + 16, 16) == 16, "IV not updated with last cipher block\n");

    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptDecrypt(Key, Output, 32, NULL, Iv, sizeof(Iv), Decrypted, sizeof(Decrypted), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 32UL);
    ok(RtlCompareMemory(Decrypted, AesPlain, 32) == 32, "CBC decrypt mismatch\n");

    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 17, NULL, NULL, 0, Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_BUFFER_SIZE);
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, NULL, Iv, 8, Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, NULL, NULL, 0, Output, 8, &Result, 0);
    ok_eq_status(Status, STATUS_BUFFER_TOO_SMALL);

    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 5, NULL, Iv, sizeof(Iv), Output, sizeof(Output), &Result, BCRYPT_BLOCK_PADDING);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 16UL);
    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptDecrypt(Key, Output, 16, NULL, Iv, sizeof(Iv), Decrypted, sizeof(Decrypted), &Result, BCRYPT_BLOCK_PADDING);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 5UL);
    ok(RtlCompareMemory(Decrypted, AesPlain, 5) == 5, "padded round trip mismatch\n");

    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, NULL, Iv, sizeof(Iv), Output, sizeof(Output), &Result, BCRYPT_BLOCK_PADDING);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 32UL);

    RtlCopyMemory(Iv, AesIv, sizeof(Iv));
    Status = BCryptDecrypt(Key, (PUCHAR)AesCbcCipher, 16, NULL, Iv, sizeof(Iv), Decrypted, sizeof(Decrypted), &Result, BCRYPT_BLOCK_PADDING);
    ok_eq_status(Status, STATUS_DATA_ERROR);

    Status = BCryptExportKey(Key, NULL, BCRYPT_KEY_DATA_BLOB, Blob, sizeof(Blob), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, (ULONG)sizeof(Blob));
    ok_eq_ulong(((BCRYPT_KEY_DATA_BLOB_HEADER *)Blob)->dwMagic, (ULONG)BCRYPT_KEY_DATA_BLOB_MAGIC);
    ok_eq_ulong(((BCRYPT_KEY_DATA_BLOB_HEADER *)Blob)->cbKeyData, 16UL);
    ok(RtlCompareMemory(Blob + sizeof(BCRYPT_KEY_DATA_BLOB_HEADER), AesKey, 16) == 16, "exported key mismatch\n");

    Status = BCryptSetProperty(Key, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                               (ULONG)((wcslen(BCRYPT_CHAIN_MODE_ECB) + 1) * sizeof(WCHAR)), 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, NULL, NULL, 0, Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok(RtlCompareMemory(Output, AesEcbCipher, 16) == 16, "AES-128-ECB vector SP800-38A F.1.1 mismatch\n");
    Status = BCryptEncrypt(Key, (PUCHAR)AesPlain, 16, NULL, Iv, sizeof(Iv), Output, sizeof(Output), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    Status = BCryptDestroyKey(Key);

    ok_eq_status(Status, STATUS_SUCCESS);
Close:
    Status = BCryptCloseAlgorithmProvider(Aes, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
}

static
VOID
TestRsa(VOID)
{
    static const UCHAR Message[] = "ReactOS Gaming ksecdd RSA";
    BCRYPT_ALG_HANDLE Rsa = NULL;
    BCRYPT_KEY_HANDLE Key = NULL, Key8192 = NULL, Key16384 = NULL;
    BCRYPT_KEY_LENGTHS_STRUCT KeyLengths;
    BCRYPT_OAEP_PADDING_INFO Oaep;
    BCRYPT_RSAKEY_BLOB *Header;
    PUCHAR Blob;
    UCHAR Cipher[128];
    UCHAR Plain[128];
    ULONG PropVal = 0;
    ULONG Result = 0;
    ULONG BlobLength = 0;
    NTSTATUS Status;

    Status = BCryptOpenAlgorithmProvider(&Rsa, BCRYPT_RSA_ALGORITHM, NULL, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;

    RtlZeroMemory(&KeyLengths, sizeof(KeyLengths));
    Status = BCryptGetProperty(Rsa, BCRYPT_KEY_LENGTHS, (PUCHAR)&KeyLengths, sizeof(KeyLengths), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, (ULONG)sizeof(KeyLengths));
    ok_eq_ulong(KeyLengths.dwMinLength, 512UL);
    ok_eq_ulong(KeyLengths.dwMaxLength, 8192UL);
    ok_eq_ulong(KeyLengths.dwIncrement, 64UL);

    Status = BCryptGenerateKeyPair(Rsa, &Key8192, 8192, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status))
    {
        PropVal = 0;
        Status = BCryptGetProperty(Key8192, BCRYPT_KEY_LENGTH, (PUCHAR)&PropVal, sizeof(PropVal), &Result, 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        ok_eq_ulong(PropVal, 8192UL);
        PropVal = 0;
        Status = BCryptGetProperty(Key8192, BCRYPT_KEY_STRENGTH, (PUCHAR)&PropVal, sizeof(PropVal), &Result, 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        ok_eq_ulong(PropVal, 8192UL);
        PropVal = 0;
        Status = BCryptGetProperty(Key8192, BCRYPT_BLOCK_LENGTH, (PUCHAR)&PropVal, sizeof(PropVal), &Result, 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        ok_eq_ulong(PropVal, 1024UL);
        Status = BCryptDestroyKey(Key8192);
        ok_eq_status(Status, STATUS_SUCCESS);
    }

    Status = BCryptGenerateKeyPair(Rsa, &Key16384, 16384, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    Status = BCryptGenerateKeyPair(Rsa, &Key, 1000, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptGenerateKeyPair(Rsa, &Key, 1024, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Close;

    PropVal = 0;
    Status = BCryptGetProperty(Key, BCRYPT_BLOCK_LENGTH, (PUCHAR)&PropVal, sizeof(PropVal), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(PropVal, 128UL);
    PropVal = 0;
    Status = BCryptGetProperty(Key, BCRYPT_KEY_STRENGTH, (PUCHAR)&PropVal, sizeof(PropVal), &Result, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(PropVal, 1024UL);

    Status = BCryptExportKey(Key, NULL, BCRYPT_RSAPUBLIC_BLOB, NULL, 0, &BlobLength, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptFinalizeKeyPair(Key, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptFinalizeKeyPair(Key, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);

    Status = BCryptExportKey(Key, NULL, BCRYPT_RSAPUBLIC_BLOB, NULL, 0, &BlobLength, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(BlobLength, (ULONG)(sizeof(BCRYPT_RSAKEY_BLOB) + 3 + 128));
    Blob = ExAllocatePoolWithTag(NonPagedPool, 1024, 'tseT');
    ok(Blob != NULL, "no memory\n");
    if (Blob)
    {
        Status = BCryptExportKey(Key, NULL, BCRYPT_RSAPUBLIC_BLOB, Blob, 1024, &Result, 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        Header = (BCRYPT_RSAKEY_BLOB *)Blob;
        ok_eq_ulong(Header->Magic, (ULONG)BCRYPT_RSAPUBLIC_MAGIC);
        ok_eq_ulong(Header->BitLength, 1024UL);
        ok_eq_ulong(Header->cbPublicExp, 3UL);
        ok_eq_ulong(Header->cbModulus, 128UL);
        ok_eq_ulong(Header->cbPrime1, 0UL);
        ok(Blob[sizeof(*Header)] == 1 && Blob[sizeof(*Header) + 1] == 0 && Blob[sizeof(*Header) + 2] == 1,
           "public exponent is not 65537\n");
        ok((Blob[sizeof(*Header) + 3] & 0x80) != 0, "modulus top bit not set\n");

        Status = BCryptExportKey(Key, NULL, BCRYPT_RSAFULLPRIVATE_BLOB, Blob, 1024, &Result, 0);
        ok_eq_status(Status, STATUS_SUCCESS);
        ok_eq_ulong(Header->Magic, (ULONG)BCRYPT_RSAFULLPRIVATE_MAGIC);
        ok_eq_ulong(Header->cbPrime1, 64UL);
        ok_eq_ulong(Header->cbPrime2, 64UL);
        ok_eq_ulong(Result, (ULONG)(sizeof(*Header) + 3 + 128 + 64 * 2 + 64 * 3 + 128));
        ExFreePoolWithTag(Blob, 'tseT');
    }

    Status = BCryptEncrypt(Key, (PUCHAR)Message, sizeof(Message), NULL, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_PKCS1);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 128UL);
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), NULL, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_PKCS1);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, (ULONG)sizeof(Message));
    ok(RtlCompareMemory(Plain, Message, sizeof(Message)) == sizeof(Message), "PKCS1 round trip mismatch\n");

    Cipher[5] ^= 0x55;
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), NULL, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_PKCS1);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    Oaep.pszAlgId = BCRYPT_SHA1_ALGORITHM;
    Oaep.pbLabel = NULL;
    Oaep.cbLabel = 0;
    Status = BCryptEncrypt(Key, (PUCHAR)Message, sizeof(Message), &Oaep, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), &Oaep, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, (ULONG)sizeof(Message));
    ok(RtlCompareMemory(Plain, Message, sizeof(Message)) == sizeof(Message), "OAEP round trip mismatch\n");

    Oaep.pszAlgId = L"sha1";
    Oaep.pbLabel = NULL;
    Oaep.cbLabel = 0;
    Status = BCryptEncrypt(Key, (PUCHAR)Message, sizeof(Message), &Oaep, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), &Oaep, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, (ULONG)sizeof(Message));

    Oaep.pszAlgId = BCRYPT_SHA1_ALGORITHM;
    Oaep.pbLabel = NULL;
    Oaep.cbLabel = 4;
    Status = BCryptEncrypt(Key, (PUCHAR)Message, sizeof(Message), &Oaep, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), &Oaep, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    Oaep.pszAlgId = BCRYPT_SHA1_ALGORITHM;
    Oaep.pbLabel = NULL;
    Oaep.cbLabel = 0;
    Status = BCryptEncrypt(Key, NULL, 0, NULL, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_PKCS1);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), NULL, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_PKCS1);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 0UL);
    Status = BCryptEncrypt(Key, NULL, 0, &Oaep, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptDecrypt(Key, Cipher, sizeof(Cipher), &Oaep, NULL, 0, Plain, sizeof(Plain), &Result, BCRYPT_PAD_OAEP);
    ok_eq_status(Status, STATUS_SUCCESS);
    ok_eq_ulong(Result, 0UL);

    Status = BCryptEncrypt(Key, (PUCHAR)Message, sizeof(Message), NULL, NULL, 0, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_NONE);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptEncrypt(Key, (PUCHAR)Message, sizeof(Message), NULL, NULL, 16, Cipher, sizeof(Cipher), &Result, BCRYPT_PAD_PKCS1);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    Status = BCryptDestroyKey(Key);

    ok_eq_status(Status, STATUS_SUCCESS);
Close:
    Status = BCryptCloseAlgorithmProvider(Rsa, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
}

static
VOID
TestRngAndErrors(VOID)
{
    BCRYPT_ALG_HANDLE Rng = NULL, Bogus = NULL;
    BCRYPT_KEY_HANDLE FakeKey = NULL;
    UCHAR First[64], Second[64];
    ULONG i, NonZero = 0, Result = 0;
    NTSTATUS Status;

    Status = BCryptOpenAlgorithmProvider(&Bogus, L"FOO", NULL, 0);
    ok_eq_status(Status, STATUS_NOT_FOUND);
    Status = BCryptOpenAlgorithmProvider(&Bogus, BCRYPT_AES_ALGORITHM, L"Nope", 0);
    ok_eq_status(Status, STATUS_NOT_FOUND);
    Status = BCryptOpenAlgorithmProvider(&Bogus, BCRYPT_AES_ALGORITHM, NULL, 0x1000);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptOpenAlgorithmProvider(&Bogus, BCRYPT_AES_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    ok_eq_status(Status, STATUS_NOT_SUPPORTED);

    Status = BCryptGenRandom(BCRYPT_RNG_ALG_HANDLE, First, sizeof(First), 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptCloseAlgorithmProvider(BCRYPT_RNG_ALG_HANDLE, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptGetProperty(BCRYPT_RSA_ALG_HANDLE, BCRYPT_ALGORITHM_NAME, NULL, 0, &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptSetProperty(BCRYPT_AES_CBC_ALG_HANDLE, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC, 0x20, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptGenerateKeyPair(BCRYPT_RSA_ALG_HANDLE, &FakeKey, 1024, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptGenerateSymmetricKey(BCRYPT_AES_CBC_ALG_HANDLE, &FakeKey, NULL, 0, (PUCHAR)AesKey, sizeof(AesKey), 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptFinalizeKeyPair((BCRYPT_KEY_HANDLE)BCRYPT_RSA_ALG_HANDLE, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptDestroyKey((BCRYPT_KEY_HANDLE)BCRYPT_RSA_ALG_HANDLE);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptDestroyKey((BCRYPT_KEY_HANDLE)(ULONG_PTR)-1);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptEncrypt((BCRYPT_KEY_HANDLE)BCRYPT_AES_CBC_ALG_HANDLE, (PUCHAR)AesPlain, 16, NULL, NULL, 0, First, sizeof(First), &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptExportKey((BCRYPT_KEY_HANDLE)BCRYPT_RSA_ALG_HANDLE, NULL, BCRYPT_RSAPUBLIC_BLOB, NULL, 0, &Result, 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);

    Status = BCryptOpenAlgorithmProvider(&Rng, BCRYPT_RNG_ALGORITHM, NULL, 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;

    Status = BCryptSetProperty(Rng, BCRYPT_CHAINING_MODE, NULL, 0, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptGenRandom(Rng, NULL, 0, 0);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);

    RtlZeroMemory(First, sizeof(First));
    RtlZeroMemory(Second, sizeof(Second));
    Status = BCryptGenRandom(Rng, First, sizeof(First), 0);
    ok_eq_status(Status, STATUS_SUCCESS);
    Status = BCryptGenRandom(NULL, Second, sizeof(Second), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    ok_eq_status(Status, STATUS_SUCCESS);
    for (i = 0; i < sizeof(First); i++)
        NonZero += First[i] != 0;
    ok(NonZero > 32, "only %lu non zero random bytes\n", NonZero);
    ok(RtlCompareMemory(First, Second, sizeof(First)) != sizeof(First), "two random buffers are equal\n");
    Status = BCryptGenRandom(NULL, First, sizeof(First), 0);
    ok_eq_status(Status, STATUS_INVALID_HANDLE);
    Status = BCryptGenRandom(Rng, First, sizeof(First), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    ok_eq_status(Status, STATUS_INVALID_PARAMETER);
    Status = BCryptGenRandom(Rng, First, sizeof(First), BCRYPT_RNG_USE_ENTROPY_IN_BUFFER);
    ok_eq_status(Status, STATUS_SUCCESS);

    Status = BCryptCloseAlgorithmProvider(Rng, 0);

    ok_eq_status(Status, STATUS_SUCCESS);
}

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    LARGE_INTEGER Start, End, Frequency;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KsecBCrypt";

    Start = KeQueryPerformanceCounter(&Frequency);
    TestRealtekSequence();
    End = KeQueryPerformanceCounter(NULL);
    if (Frequency.QuadPart != 0)
    {
        trace("Realtek StartDevice sequence (RSA-1024 keygen): %I64u ms\n",
              (End.QuadPart - Start.QuadPart) * 1000 / Frequency.QuadPart);
    }

    TestAes();
    TestRsa();
    TestRngAndErrors();

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
