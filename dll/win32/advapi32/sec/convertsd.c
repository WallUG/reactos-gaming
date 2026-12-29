/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS system libraries
 * FILE:            lib/advapi32/sec/convertsd.c
 * PURPOSE:         Conversion between security descriptors and access masks
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <advapi32.h>
WINE_DEFAULT_DEBUG_CHANNEL(advapi);

/* The size of an absolute security descriptor */
#define NT6_SECURITY_DESCRIPTOR_SIZE (sizeof(ULONG) * 5)

/*
 * ConvertSecurityDescriptorToAccess and ConvertAccessToSecurityDescriptor
 * convert between a security descriptor and the access mask of a trustee.
 *
 * The DACL is evaluated for the exact trustee that is given: the allow ACEs
 * of that trustee grant their masks and the deny ACEs remove them. The group
 * membership of the trustee is not taken into account, because
 * GetEffectiveRightsFromAcl (which would need it) is not implemented in this
 * tree. The result is therefore the access that the trustee has directly,
 * without the rights that come from the groups it belongs to. This is a
 * deviation from Windows and it is documented in docs/nt6/ETAPA2.md.
 */

static BOOL Nt6GetAce(PACL Acl, ULONG Index, PACE_HEADER *Ace, ULONG *AceSize);
static BOOL Nt6GetTrusteeSid(LPCWSTR Name, DWORD NameType, PSID *Sid);
static BOOL Nt6SidMatches(PACE_HEADER Ace, PSID Sid, ULONG AceSize);

/*
 * Walks the ACEs of an ACL. The kernel does not export GetAce and this tree
 * does not implement it either, so the list is walked by hand, bounded by the
 * size of the ACL and by the size of every ACE.
 */
static BOOL
Nt6GetAce(PACL Acl, ULONG Index, PACE_HEADER *Ace, ULONG *AceSize)
{
    ULONG i;
    PUCHAR Current;
    PUCHAR End;

    if (Acl == NULL || Acl->AceCount <= Index)
        return FALSE;

    if (Acl->AclSize < sizeof(ACL))
        return FALSE;

    Current = (PUCHAR)Acl + sizeof(ACL);
    End = (PUCHAR)Acl + Acl->AclSize;

    for (i = 0; i < Acl->AceCount; i++)
    {
        PACE_HEADER Header;

        if (Current + sizeof(ACE_HEADER) > End)
            return FALSE;

        Header = (PACE_HEADER)Current;
        if (Header->AceSize < sizeof(ACE_HEADER) || Current + Header->AceSize > End)
            return FALSE;

        if (i == Index)
        {
            *Ace = Header;
            *AceSize = Header->AceSize;
            return TRUE;
        }

        Current += Header->AceSize;
    }

    return FALSE;
}

/*
 * Resolves the name of the trustee to a SID. The local system resolves the
 * user, group, alias and well known group names.
 */
static BOOL
Nt6GetTrusteeSid(LPCWSTR Name, DWORD NameType, PSID *Sid)
{
    DWORD SidSize = 0;
    DWORD DomainNameSize = 0;
    DWORD Error;
    SID_NAME_USE SidUse;

    if (Name == NULL || *Name == 0)
    {
        SetLastError(ERROR_INVALID_NAME);
        return FALSE;
    }

    /* The name type is informational for the lookup: the local system
     * resolves all of them by name. */
    switch (NameType)
    {
        case TRUSTEE_IS_USER:
        case TRUSTEE_IS_GROUP:
        case TRUSTEE_IS_ALIAS:
        case TRUSTEE_IS_COMPUTER:
        case TRUSTEE_IS_DOMAIN:
        case TRUSTEE_IS_WELL_KNOWN_GROUP:
            break;
        default:
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
    }

    /* The first call returns the size that is needed */
    if (!LookupAccountNameW(NULL, Name, NULL, &SidSize, NULL, &DomainNameSize, &SidUse))
    {
        /* The lookup reports the reason through the last error */
        if (SidSize == 0)
        {
            if (GetLastError() == ERROR_SUCCESS)
                SetLastError(ERROR_INVALID_NAME);
            return FALSE;
        }
    }

    *Sid = LocalAlloc(LMEM_ZEROINIT, SidSize);
    if (*Sid == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    if (!LookupAccountNameW(NULL, Name, *Sid, &SidSize, NULL, &DomainNameSize, &SidUse))
    {
        Error = GetLastError();
        LocalFree(*Sid);
        *Sid = NULL;
        SetLastError(Error);
        return FALSE;
    }

    return TRUE;
}

/*
 * Checks whether the SID of an ACE is the one of the trustee. The size of the
 * ACE is checked so that a truncated ACE is not read out of bounds.
 */
static BOOL
Nt6SidMatches(PACE_HEADER Ace, PSID Sid, ULONG AceSize)
{
    PSID AceSid = NULL;
    ULONG SidLength;

    switch (Ace->AceType)
    {
        case ACCESS_ALLOWED_ACE_TYPE:
        case ACCESS_DENIED_ACE_TYPE:
            AceSid = &((PACCESS_ALLOWED_ACE)Ace)->SidStart;
            SidLength = FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart);
            break;

        case ACCESS_ALLOWED_OBJECT_ACE_TYPE:
        case ACCESS_DENIED_OBJECT_ACE_TYPE:
            AceSid = &((PACCESS_ALLOWED_OBJECT_ACE)Ace)->SidStart;
            SidLength = FIELD_OFFSET(ACCESS_ALLOWED_OBJECT_ACE, SidStart);
            break;

        default:
            /* The other ACE types do not carry an access mask */
            return FALSE;
    }

    if (AceSize < SidLength + sizeof(ULONG))
        return FALSE;

    /* The SID has to fit in the ACE */
    if (!IsValidSid(AceSid))
        return FALSE;

    if (RtlLengthSid(AceSid) > AceSize - SidLength)
        return FALSE;

    return EqualSid(AceSid, Sid);
}

/*
 * @implemented
 */
BOOL
WINAPI
ConvertSecurityDescriptorToAccessW(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                                   LPDWORD lpdwAccess,
                                   LPWSTR pszName,
                                   DWORD dwNameType)
{
    PSID Sid = NULL;
    PACL Dacl = NULL;
    BOOL DaclPresent = FALSE;
    BOOL DaclDefaulted = FALSE;
    ACCESS_MASK Granted = 0;
    ACCESS_MASK Denied = 0;
    ULONG i;

    if (pSecurityDescriptor == NULL || lpdwAccess == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!Nt6GetTrusteeSid(pszName, dwNameType, &Sid))
        return FALSE;

    if (!GetSecurityDescriptorDacl(pSecurityDescriptor, &DaclPresent, &Dacl,
                                   &DaclDefaulted))
    {
        LocalFree(Sid);
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!DaclPresent || Dacl == NULL)
    {
        /* Without a DACL everybody has full access */
        *lpdwAccess = GENERIC_ALL;
        LocalFree(Sid);
        return TRUE;
    }

    for (i = 0; i < Dacl->AceCount; i++)
    {
        PACE_HEADER Ace;
        ULONG AceSize;

        if (!Nt6GetAce(Dacl, i, &Ace, &AceSize))
            break;

        /* The inherit only ACEs never apply to the object itself */
        if (Ace->AceFlags & INHERIT_ONLY_ACE)
            continue;

        if (!Nt6SidMatches(Ace, Sid, AceSize))
            continue;

        switch (Ace->AceType)
        {
            case ACCESS_ALLOWED_ACE_TYPE:
            case ACCESS_ALLOWED_OBJECT_ACE_TYPE:
                Granted |= ((PACCESS_ALLOWED_ACE)Ace)->Mask;
                break;

            case ACCESS_DENIED_ACE_TYPE:
            case ACCESS_DENIED_OBJECT_ACE_TYPE:
                Denied |= ((PACCESS_DENIED_ACE)Ace)->Mask;
                break;

            default:
                break;
        }
    }

    *lpdwAccess = Granted & ~Denied;

    LocalFree(Sid);
    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
ConvertSecurityDescriptorToAccessA(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                                   LPDWORD lpdwAccess,
                                   LPSTR pszName,
                                   DWORD dwNameType)
{
    WCHAR NameBuffer[256];
    BOOL Result;

    if (pszName == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!MultiByteToWideChar(CP_ACP, 0, pszName, -1, NameBuffer, ARRAYSIZE(NameBuffer)))
        return FALSE;

    Result = ConvertSecurityDescriptorToAccessW(pSecurityDescriptor, lpdwAccess,
                                                NameBuffer, dwNameType);
    return Result;
}

/*
 * @implemented
 */
BOOL
WINAPI
ConvertAccessToSecurityDescriptorW(DWORD dwAccess,
                                  LPWSTR pszName,
                                  DWORD dwNameType,
                                  PSECURITY_DESCRIPTOR pOldSecurityDescriptor,
                                  PSECURITY_DESCRIPTOR *pNewSecurityDescriptor,
                                  LPBOOL lpbSecurityDescriptorAllocated)
{
    PSID Sid = NULL;
    PSID Owner = NULL;
    PSID Group = NULL;
    BOOL OwnerDefaulted = FALSE;
    BOOL GroupDefaulted = FALSE;
    ULONG SidLength;
    ULONG AclSize;
    ULONG BufferSize;
    ULONG OwnerOffset = 0;
    ULONG GroupOffset = 0;
    PBYTE Buffer;
    PSECURITY_DESCRIPTOR NewDescriptor;
    PACL Acl;
    PACCESS_ALLOWED_ACE Ace;

    if (pNewSecurityDescriptor == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    *pNewSecurityDescriptor = NULL;
    if (lpbSecurityDescriptorAllocated != NULL)
        *lpbSecurityDescriptorAllocated = FALSE;

    if (!Nt6GetTrusteeSid(pszName, dwNameType, &Sid))
        return FALSE;

    SidLength = GetLengthSid(Sid);

    /* The ACL holds the header and one allow ACE with the SID */
    AclSize = sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(ULONG) + SidLength;

    /* The security descriptor, the ACL and the SIDs of the owner and the group
     * live in the same allocation, so that the descriptor does not point to
     * anything that the caller could free. */
    BufferSize = NT6_SECURITY_DESCRIPTOR_SIZE + AclSize;
    Buffer = LocalAlloc(LMEM_ZEROINIT, BufferSize);
    if (Buffer == NULL)
    {
        LocalFree(Sid);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    NewDescriptor = (PSECURITY_DESCRIPTOR)Buffer;
    Acl = (PACL)(Buffer + NT6_SECURITY_DESCRIPTOR_SIZE);

    /* The ACL */
    Acl->AclRevision = ACL_REVISION;
    Acl->Sbz1 = 0;
    Acl->AclSize = AclSize;
    Acl->AceCount = 1;

    Ace = (PACCESS_ALLOWED_ACE)(Acl + 1);
    Ace->Header.AceType = ACCESS_ALLOWED_ACE_TYPE;
    Ace->Header.AceFlags = 0;
    Ace->Header.AceSize = sizeof(ACCESS_ALLOWED_ACE) - sizeof(ULONG) + SidLength;
    Ace->Mask = dwAccess;
    RtlCopyMemory(&Ace->SidStart, Sid, SidLength);

    if (!InitializeSecurityDescriptor(NewDescriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(NewDescriptor, TRUE, Acl, FALSE))
    {
        LocalFree(Buffer);
        LocalFree(Sid);
        return FALSE;
    }

    /* The owner and the group of the old descriptor are kept, if any. They
     * are copied into the same allocation. */
    if (pOldSecurityDescriptor != NULL &&
        GetSecurityDescriptorOwner(pOldSecurityDescriptor, &Owner, &OwnerDefaulted) &&
        GetSecurityDescriptorGroup(pOldSecurityDescriptor, &Group, &GroupDefaulted))
    {
        if (Owner != NULL)
        {
            OwnerOffset = BufferSize;
            BufferSize += GetLengthSid(Owner);
            Buffer = LocalReAlloc(Buffer, BufferSize, LMEM_ZEROINIT);
            if (Buffer == NULL)
            {
                LocalFree(Sid);
                SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                return FALSE;
            }
            NewDescriptor = (PSECURITY_DESCRIPTOR)Buffer;
            RtlCopyMemory(Buffer + OwnerOffset, Owner, GetLengthSid(Owner));
            if (!SetSecurityDescriptorOwner(NewDescriptor, (PSID)(Buffer + OwnerOffset), FALSE))
            {
                LocalFree(Buffer);
                LocalFree(Sid);
                return FALSE;
            }
        }

        if (Group != NULL)
        {
            GroupOffset = BufferSize;
            BufferSize += GetLengthSid(Group);
            Buffer = LocalReAlloc(Buffer, BufferSize, LMEM_ZEROINIT);
            if (Buffer == NULL)
            {
                LocalFree(Sid);
                SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                return FALSE;
            }
            NewDescriptor = (PSECURITY_DESCRIPTOR)Buffer;
            RtlCopyMemory(Buffer + GroupOffset, Group, GetLengthSid(Group));
            if (!SetSecurityDescriptorGroup(NewDescriptor, (PSID)(Buffer + GroupOffset), FALSE))
            {
                LocalFree(Buffer);
                LocalFree(Sid);
                return FALSE;
            }
        }
    }

    LocalFree(Sid);

    *pNewSecurityDescriptor = NewDescriptor;
    if (lpbSecurityDescriptorAllocated != NULL)
        *lpbSecurityDescriptorAllocated = TRUE;

    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
ConvertAccessToSecurityDescriptorA(DWORD dwAccess,
                                  LPSTR pszName,
                                  DWORD dwNameType,
                                  PSECURITY_DESCRIPTOR pOldSecurityDescriptor,
                                  PSECURITY_DESCRIPTOR *pNewSecurityDescriptor,
                                  LPBOOL lpbSecurityDescriptorAllocated)
{
    WCHAR NameBuffer[256];

    if (pszName == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!MultiByteToWideChar(CP_ACP, 0, pszName, -1, NameBuffer, ARRAYSIZE(NameBuffer)))
        return FALSE;

    return ConvertAccessToSecurityDescriptorW(dwAccess, NameBuffer, dwNameType,
                                              pOldSecurityDescriptor,
                                              pNewSecurityDescriptor,
                                              lpbSecurityDescriptorAllocated);
}

static BOOL
Nt6AceSid(PACE_HEADER Ace, PSID *SidOut)
{
    switch (Ace->AceType)
    {
        case ACCESS_ALLOWED_ACE_TYPE:
        case ACCESS_DENIED_ACE_TYPE:
            *SidOut = &((PACCESS_ALLOWED_ACE)Ace)->SidStart;
            return TRUE;
        case ACCESS_ALLOWED_OBJECT_ACE_TYPE:
        case ACCESS_DENIED_OBJECT_ACE_TYPE:
            *SidOut = &((PACCESS_ALLOWED_OBJECT_ACE)Ace)->SidStart;
            return TRUE;
        default:
            return FALSE;
    }
}

/*
 * Returns TRUE if Sid is already present in the list of SeenSids.
 */
static BOOL
Nt6SidSeen(PSID *SeenSids, ULONG SeenCount, PSID Sid)
{
    ULONG i;
    for (i = 0; i < SeenCount; i++)
        if (EqualSid(SeenSids[i], Sid))
            return TRUE;
    return FALSE;
}

/*
 * Evaluates the DACL of a security descriptor and returns one TRUSTEE_ACCESS
 * entry per unique trustee (SID) found in the DACL. Each entry holds the
 * effective access (allow ACEs grant, deny ACEs revoke) for that trustee.
 *
 * pObjectName is accepted for API compatibility but is not used to resolve
 * the descriptor: the caller is expected to have already supplied it through
 * psd.
 */
DWORD
WINAPI
ConvertSecurityDescriptorToAccessNamedW(
    PSECURITY_DESCRIPTOR psd,
    LPCWSTR              pObjectName,
    PTRUSTEE_ACCESSW     pTrusteeAccess,
    LPDWORD              lpcTrusteeAccess,
    LPDWORD              lpcAccessEntries)
{
    PACL Dacl = NULL;
    BOOL DaclPresent = FALSE;
    BOOL DaclDefaulted = FALSE;
    PSID SeenSids[32];
    ULONG SeenCount = 0;
    ULONG UniqueCount = 0;
    ULONG i, j;
    DWORD error = ERROR_SUCCESS;

    UNREFERENCED_PARAMETER(pObjectName);

    if (psd == NULL || lpcTrusteeAccess == NULL || lpcAccessEntries == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    *lpcTrusteeAccess = 0;
    *lpcAccessEntries = 0;

    if (!GetSecurityDescriptorDacl(psd, &DaclPresent, &Dacl, &DaclDefaulted))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    /* Without a DACL everybody has full access: no trustee entries to report */
    if (!DaclPresent || Dacl == NULL)
        return ERROR_SUCCESS;

    /* First pass: count unique trustees (SIDs) in the DACL */
    for (i = 0; i < Dacl->AceCount; i++)
    {
        PACE_HEADER Ace;
        ULONG AceSize;
        PSID AceSid;

        if (!Nt6GetAce(Dacl, i, &Ace, &AceSize))
            break;
        if (Ace->AceFlags & INHERIT_ONLY_ACE)
            continue;
        if (!Nt6AceSid(Ace, &AceSid))
            continue;
        if (!IsValidSid(AceSid))
            continue;
        if (Nt6SidSeen(SeenSids, SeenCount, AceSid))
            continue;
        if (SeenCount < ARRAYSIZE(SeenSids))
            SeenSids[SeenCount++] = AceSid;
        UniqueCount++;
    }

    if (UniqueCount == 0)
        return ERROR_SUCCESS;

    if (pTrusteeAccess == NULL)
    {
        *lpcTrusteeAccess = UniqueCount;
        *lpcAccessEntries = UniqueCount;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return ERROR_INSUFFICIENT_BUFFER;
    }

    if (*lpcTrusteeAccess < UniqueCount)
    {
        *lpcTrusteeAccess = UniqueCount;
        *lpcAccessEntries = UniqueCount;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return ERROR_INSUFFICIENT_BUFFER;
    }

    /* Second pass: fill the result array */
    SeenCount = 0;
    for (i = 0; i < Dacl->AceCount; i++)
    {
        PACE_HEADER Ace;
        ULONG AceSize;
        PSID AceSid;
        ACCESS_MASK Granted = 0;
        ACCESS_MASK Denied = 0;

        if (!Nt6GetAce(Dacl, i, &Ace, &AceSize))
            break;
        if (Ace->AceFlags & INHERIT_ONLY_ACE)
            continue;
        if (!Nt6AceSid(Ace, &AceSid))
            continue;
        if (!IsValidSid(AceSid))
            continue;
        if (Nt6SidSeen(SeenSids, SeenCount, AceSid))
            continue;

        /* Mark this SID as seen */
        if (SeenCount < ARRAYSIZE(SeenSids))
            SeenSids[SeenCount++] = AceSid;

        /* Compute effective access for this trustee across all ACEs */
        for (j = 0; j < Dacl->AceCount; j++)
        {
            PACE_HEADER Ace2;
            ULONG AceSize2;
            PSID Ace2Sid;

            if (!Nt6GetAce(Dacl, j, &Ace2, &AceSize2))
                break;
            if (Ace2->AceFlags & INHERIT_ONLY_ACE)
                continue;
            if (!Nt6AceSid(Ace2, &Ace2Sid))
                continue;
            if (!IsValidSid(Ace2Sid))
                continue;
            if (!EqualSid(Ace2Sid, AceSid))
                continue;

            switch (Ace2->AceType)
            {
                case ACCESS_ALLOWED_ACE_TYPE:
                case ACCESS_ALLOWED_OBJECT_ACE_TYPE:
                    Granted |= ((PACCESS_ALLOWED_ACE)Ace2)->Mask;
                    break;
                case ACCESS_DENIED_ACE_TYPE:
                case ACCESS_DENIED_OBJECT_ACE_TYPE:
                    Denied |= ((PACCESS_DENIED_ACE)Ace2)->Mask;
                    break;
                default:
                    break;
            }
        }

        pTrusteeAccess[SeenCount - 1].lpProperty = NULL;
        pTrusteeAccess[SeenCount - 1].Access = Granted & ~Denied;
        pTrusteeAccess[SeenCount - 1].fAccessFlags = 0;
        pTrusteeAccess[SeenCount - 1].fReturnedAccess = 0;
    }

    *lpcTrusteeAccess = UniqueCount;
    *lpcAccessEntries = UniqueCount;

    return error;
}

/*
 * ANSI wrapper: converts the object name from ANSI to UTF-16 and delegates
 * to the wide variant.
 */
DWORD
WINAPI
ConvertSecurityDescriptorToAccessNamedA(
    PSECURITY_DESCRIPTOR psd,
    LPCSTR               pObjectName,
    PTRUSTEE_ACCESSA     pTrusteeAccess,
    LPDWORD              lpcTrusteeAccess,
    LPDWORD              lpcAccessEntries)
{
    WCHAR NameBuffer[256];
    DWORD result;

    if (psd == NULL || lpcTrusteeAccess == NULL || lpcAccessEntries == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    if (pObjectName != NULL &&
        !MultiByteToWideChar(CP_ACP, 0, pObjectName, -1,
                             NameBuffer, ARRAYSIZE(NameBuffer)))
    {
        return GetLastError();
    }

    /* The wide variant does not use pObjectName, so we can pass NULL. */
    result = ConvertSecurityDescriptorToAccessNamedW(psd, NULL,
                                                     (PTRUSTEE_ACCESSW)pTrusteeAccess,
                                                     lpcTrusteeAccess,
                                                     lpcAccessEntries);
    return result;
}

/*
 * GetAccessPermissionsForObjectW delegates to ConvertSecurityDescriptorToAccessNamedW.
 * The ObjectType parameter is accepted for API compatibility.
 */
DWORD
WINAPI
GetAccessPermissionsForObjectW(
    LPCWSTR        lpObjectName,
    SE_OBJECT_TYPE ObjectType,
    PSECURITY_DESCRIPTOR psd,
    PTRUSTEE_ACCESSW pTrusteeAccess,
    LPDWORD        lpcTrusteeAccess)
{
    DWORD cEntries = 0;

    UNREFERENCED_PARAMETER(lpObjectName);
    UNREFERENCED_PARAMETER(ObjectType);

    if (psd == NULL || lpcTrusteeAccess == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    return ConvertSecurityDescriptorToAccessNamedW(psd, NULL, pTrusteeAccess,
                                                   lpcTrusteeAccess, &cEntries);
}

/*
 * ANSI wrapper for GetAccessPermissionsForObjectW.
 */
DWORD
WINAPI
GetAccessPermissionsForObjectA(
    LPCSTR         lpObjectName,
    SE_OBJECT_TYPE ObjectType,
    PSECURITY_DESCRIPTOR psd,
    PTRUSTEE_ACCESSA pTrusteeAccess,
    LPDWORD        lpcTrusteeAccess)
{
    WCHAR NameBuffer[256];
    DWORD result;

    if (psd == NULL || lpcTrusteeAccess == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    if (lpObjectName != NULL &&
        !MultiByteToWideChar(CP_ACP, 0, lpObjectName, -1,
                             NameBuffer, ARRAYSIZE(NameBuffer)))
    {
        return GetLastError();
    }

    result = GetAccessPermissionsForObjectW(NULL, ObjectType, psd,
                                            (PTRUSTEE_ACCESSW)pTrusteeAccess,
                                            lpcTrusteeAccess);
    return result;
}
