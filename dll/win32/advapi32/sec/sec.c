/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS system libraries
 * FILE:            lib/advapi32/sec/sec.c
 * PURPOSE:         Security descriptor functions
 * PROGRAMMER:      Ariadne ( ariadne@xs4all.nl)
 *                  Steven Edwards ( Steven_Ed4153@yahoo.com )
 *                  Andrew Greenwood ( silverblade_uk@hotmail.com )
 * UPDATE HISTORY:
 *                  Created 01/11/98
 */

#include <advapi32.h>
WINE_DEFAULT_DEBUG_CHANNEL(advapi);

/*
 * @implemented
 */
BOOL
WINAPI
GetSecurityDescriptorControl(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                             PSECURITY_DESCRIPTOR_CONTROL pControl,
                             LPDWORD lpdwRevision)
{
    NTSTATUS Status;

    Status = RtlGetControlSecurityDescriptor(pSecurityDescriptor,
                                             pControl,
                                             (PULONG)lpdwRevision);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
GetSecurityDescriptorDacl(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                          LPBOOL lpbDaclPresent,
                          PACL *pDacl,
                          LPBOOL lpbDaclDefaulted)
{
    BOOLEAN DaclPresent;
    BOOLEAN DaclDefaulted;
    NTSTATUS Status;

    Status = RtlGetDaclSecurityDescriptor(pSecurityDescriptor,
                                          &DaclPresent,
                                          pDacl,
                                          &DaclDefaulted);
    *lpbDaclPresent = (BOOL)DaclPresent;
    *lpbDaclDefaulted = (BOOL)DaclDefaulted;

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
GetSecurityDescriptorGroup(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                           PSID *pGroup,
                           LPBOOL lpbGroupDefaulted)
{
    BOOLEAN GroupDefaulted;
    NTSTATUS Status;

    Status = RtlGetGroupSecurityDescriptor(pSecurityDescriptor,
                                           pGroup,
                                           &GroupDefaulted);
    *lpbGroupDefaulted = (BOOL)GroupDefaulted;

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
GetSecurityDescriptorOwner(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                           PSID *pOwner,
                           LPBOOL lpbOwnerDefaulted)
{
    BOOLEAN OwnerDefaulted;
    NTSTATUS Status;

    Status = RtlGetOwnerSecurityDescriptor(pSecurityDescriptor,
                                           pOwner,
                                           &OwnerDefaulted);
    *lpbOwnerDefaulted = (BOOL)OwnerDefaulted;

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
DWORD
WINAPI
GetSecurityDescriptorRMControl(PSECURITY_DESCRIPTOR SecurityDescriptor,
                               PUCHAR RMControl)
{
    if (!RtlGetSecurityDescriptorRMControl(SecurityDescriptor,
                                           RMControl))
        return ERROR_INVALID_DATA;

    return ERROR_SUCCESS;
}


/*
 * @implemented
 */
BOOL
WINAPI
GetSecurityDescriptorSacl(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                          LPBOOL lpbSaclPresent,
                          PACL *pSacl,
                          LPBOOL lpbSaclDefaulted)
{
    BOOLEAN SaclPresent;
    BOOLEAN SaclDefaulted;
    NTSTATUS Status;

    Status = RtlGetSaclSecurityDescriptor(pSecurityDescriptor,
                                          &SaclPresent,
                                          pSacl,
                                          &SaclDefaulted);
    *lpbSaclPresent = (BOOL)SaclPresent;
    *lpbSaclDefaulted = (BOOL)SaclDefaulted;

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
IsValidSecurityDescriptor(PSECURITY_DESCRIPTOR pSecurityDescriptor)
{
    BOOLEAN Result;

    Result = RtlValidSecurityDescriptor (pSecurityDescriptor);
    if (Result == FALSE)
        SetLastError(RtlNtStatusToDosError(STATUS_INVALID_SECURITY_DESCR));

    return (BOOL)Result;
}

/*
 * @implemented
 */
BOOL
WINAPI
MakeAbsoluteSD2(IN OUT PSECURITY_DESCRIPTOR pSelfRelativeSecurityDescriptor,
                OUT LPDWORD lpdwBufferSize)
{
    NTSTATUS Status;

    Status = RtlSelfRelativeToAbsoluteSD2(pSelfRelativeSecurityDescriptor,
                                          lpdwBufferSize);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
MakeSelfRelativeSD(PSECURITY_DESCRIPTOR pAbsoluteSecurityDescriptor,
                   PSECURITY_DESCRIPTOR pSelfRelativeSecurityDescriptor,
                   LPDWORD lpdwBufferLength)
{
    NTSTATUS Status;

    Status = RtlAbsoluteToSelfRelativeSD(pAbsoluteSecurityDescriptor,
                                         pSelfRelativeSecurityDescriptor,
                                         (PULONG)lpdwBufferLength);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
SetSecurityDescriptorControl(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                             SECURITY_DESCRIPTOR_CONTROL ControlBitsOfInterest,
                             SECURITY_DESCRIPTOR_CONTROL ControlBitsToSet)
{
    NTSTATUS Status;

    Status = RtlSetControlSecurityDescriptor(pSecurityDescriptor,
                                             ControlBitsOfInterest,
                                             ControlBitsToSet);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
SetSecurityDescriptorDacl(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                          BOOL bDaclPresent,
                          PACL pDacl,
                          BOOL bDaclDefaulted)
{
    NTSTATUS Status;

    Status = RtlSetDaclSecurityDescriptor(pSecurityDescriptor,
                                          bDaclPresent,
                                          pDacl,
                                          bDaclDefaulted);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
SetSecurityDescriptorGroup(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                           PSID pGroup,
                           BOOL bGroupDefaulted)
{
    NTSTATUS Status;

    Status = RtlSetGroupSecurityDescriptor(pSecurityDescriptor,
                                           pGroup,
                                           bGroupDefaulted);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL
WINAPI
SetSecurityDescriptorOwner(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                           PSID pOwner,
                           BOOL bOwnerDefaulted)
{
    NTSTATUS Status;

    Status = RtlSetOwnerSecurityDescriptor(pSecurityDescriptor,
                                           pOwner,
                                           bOwnerDefaulted);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
DWORD
WINAPI
SetSecurityDescriptorRMControl(PSECURITY_DESCRIPTOR SecurityDescriptor,
                               PUCHAR RMControl)
{
    RtlSetSecurityDescriptorRMControl(SecurityDescriptor,
                                      RMControl);

    return ERROR_SUCCESS;
}


/*
 * @implemented
 */
BOOL
WINAPI
SetSecurityDescriptorSacl(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                          BOOL bSaclPresent,
                          PACL pSacl,
                          BOOL bSaclDefaulted)
{
    NTSTATUS Status;

    Status = RtlSetSaclSecurityDescriptor(pSecurityDescriptor,
                                          bSaclPresent,
                                          pSacl,
                                          bSaclDefaulted);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
VOID
WINAPI
QuerySecurityAccessMask(IN SECURITY_INFORMATION SecurityInformation,
                        OUT LPDWORD DesiredAccess)
{
    *DesiredAccess = 0;

    if (SecurityInformation & (OWNER_SECURITY_INFORMATION |
                               GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION))
    {
        *DesiredAccess |= READ_CONTROL;
    }

    if (SecurityInformation & SACL_SECURITY_INFORMATION)
        *DesiredAccess |= ACCESS_SYSTEM_SECURITY;
}


/*
 * @implemented
 */
VOID
WINAPI
SetSecurityAccessMask(IN SECURITY_INFORMATION SecurityInformation,
                      OUT LPDWORD DesiredAccess)
{
    *DesiredAccess = 0;

    if (SecurityInformation & (OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION))
        *DesiredAccess |= WRITE_OWNER;

    if (SecurityInformation & DACL_SECURITY_INFORMATION)
        *DesiredAccess |= WRITE_DAC;

    if (SecurityInformation & SACL_SECURITY_INFORMATION)
        *DesiredAccess |= ACCESS_SYSTEM_SECURITY;
}


/*
 * @unimplemented
 */
BOOL
WINAPI
ConvertToAutoInheritPrivateObjectSecurity(IN PSECURITY_DESCRIPTOR ParentDescriptor,
                                          IN PSECURITY_DESCRIPTOR CurrentSecurityDescriptor,
                                          OUT PSECURITY_DESCRIPTOR* NewSecurityDescriptor,
                                          IN GUID* ObjectType,
                                          IN BOOLEAN IsDirectoryObject,
                                          IN PGENERIC_MAPPING GenericMapping)
{
    UNIMPLEMENTED;
    return FALSE;
}


static
DWORD
BasepTrusteeToSid(IN PTRUSTEE_W Trustee,
                  OUT PSID *Sid,
                  OUT PSID *Allocated)
{
    DWORD SidSize = 0, DomainSize = 0;
    SID_NAME_USE Use;
    PWSTR Domain;
    PSID NewSid;

    *Allocated = NULL;

    switch (Trustee->TrusteeForm)
    {
        case TRUSTEE_IS_SID:
            if (!Trustee->ptstrName || !IsValidSid((PSID)Trustee->ptstrName))
                return ERROR_INVALID_SID;
            *Sid = (PSID)Trustee->ptstrName;
            return ERROR_SUCCESS;

        case TRUSTEE_IS_NAME:
            if (!Trustee->ptstrName)
                return ERROR_INVALID_PARAMETER;
            LookupAccountNameW(NULL, Trustee->ptstrName, NULL, &SidSize, NULL, &DomainSize, &Use);
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
                return GetLastError();
            NewSid = LocalAlloc(LMEM_FIXED, SidSize);
            Domain = LocalAlloc(LMEM_FIXED, DomainSize * sizeof(WCHAR));
            if (!NewSid || !Domain)
            {
                if (NewSid)
                    LocalFree(NewSid);
                if (Domain)
                    LocalFree(Domain);
                return ERROR_NOT_ENOUGH_MEMORY;
            }
            if (!LookupAccountNameW(NULL, Trustee->ptstrName, NewSid, &SidSize, Domain, &DomainSize, &Use))
            {
                DWORD ErrorCode = GetLastError();
                LocalFree(NewSid);
                LocalFree(Domain);
                return ErrorCode;
            }
            LocalFree(Domain);
            *Sid = NewSid;
            *Allocated = NewSid;
            return ERROR_SUCCESS;

        default:
            return ERROR_INVALID_PARAMETER;
    }
}

/*
 * @implemented
 */
DWORD
WINAPI
BuildSecurityDescriptorW(IN PTRUSTEE_W pOwner  OPTIONAL,
                         IN PTRUSTEE_W pGroup  OPTIONAL,
                         IN ULONG cCountOfAccessEntries,
                         IN PEXPLICIT_ACCESS_W pListOfAccessEntries  OPTIONAL,
                         IN ULONG cCountOfAuditEntries,
                         IN PEXPLICIT_ACCESS_W pListOfAuditEntries  OPTIONAL,
                         IN PSECURITY_DESCRIPTOR pOldSD  OPTIONAL,
                         OUT PULONG pSizeNewSD,
                         OUT PSECURITY_DESCRIPTOR* pNewSD)
{
    SECURITY_DESCRIPTOR Sd;
    PSID Owner = NULL, Group = NULL, OwnerAlloc = NULL, GroupAlloc = NULL;
    PACL OldDacl = NULL, OldSacl = NULL, NewDacl = NULL, NewSacl = NULL;
    BOOL Present, Defaulted, OwnerDefaulted = FALSE, GroupDefaulted = FALSE;
    BOOL DaclPresent = FALSE, SaclPresent = FALSE;
    SECURITY_DESCRIPTOR_CONTROL Control = 0;
    DWORD Revision, Size = 0, ErrorCode;
    PSECURITY_DESCRIPTOR Result = NULL;

    if (!pSizeNewSD || !pNewSD)
        return ERROR_INVALID_PARAMETER;

    *pNewSD = NULL;
    *pSizeNewSD = 0;

    if (!InitializeSecurityDescriptor(&Sd, SECURITY_DESCRIPTOR_REVISION))
        return GetLastError();

    if (pOldSD)
    {
        if (!IsValidSecurityDescriptor(pOldSD) ||
            !GetSecurityDescriptorControl(pOldSD, &Control, &Revision) ||
            !(Control & SE_SELF_RELATIVE))
        {
            return ERROR_INVALID_SECURITY_DESCR;
        }
        if (!GetSecurityDescriptorOwner(pOldSD, &Owner, &OwnerDefaulted) ||
            !GetSecurityDescriptorGroup(pOldSD, &Group, &GroupDefaulted) ||
            !GetSecurityDescriptorDacl(pOldSD, &Present, &OldDacl, &Defaulted))
        {
            return GetLastError();
        }
        DaclPresent = Present;
        if (!GetSecurityDescriptorSacl(pOldSD, &Present, &OldSacl, &Defaulted))
            return GetLastError();
        SaclPresent = Present;
    }

    if (pOwner)
    {
        ErrorCode = BasepTrusteeToSid(pOwner, &Owner, &OwnerAlloc);
        if (ErrorCode != ERROR_SUCCESS)
            goto Cleanup;
        OwnerDefaulted = FALSE;
    }
    if (pGroup)
    {
        ErrorCode = BasepTrusteeToSid(pGroup, &Group, &GroupAlloc);
        if (ErrorCode != ERROR_SUCCESS)
            goto Cleanup;
        GroupDefaulted = FALSE;
    }

    if (cCountOfAccessEntries)
    {
        ErrorCode = SetEntriesInAclW(cCountOfAccessEntries, pListOfAccessEntries,
                                     DaclPresent ? OldDacl : NULL, &NewDacl);
        if (ErrorCode != ERROR_SUCCESS)
            goto Cleanup;
        DaclPresent = TRUE;
    }
    if (cCountOfAuditEntries)
    {
        ErrorCode = SetEntriesInAclW(cCountOfAuditEntries, pListOfAuditEntries,
                                     SaclPresent ? OldSacl : NULL, &NewSacl);
        if (ErrorCode != ERROR_SUCCESS)
            goto Cleanup;
        SaclPresent = TRUE;
    }

    if ((Owner && !SetSecurityDescriptorOwner(&Sd, Owner, OwnerDefaulted)) ||
        (Group && !SetSecurityDescriptorGroup(&Sd, Group, GroupDefaulted)) ||
        (DaclPresent && !SetSecurityDescriptorDacl(&Sd, TRUE, NewDacl ? NewDacl : OldDacl, FALSE)) ||
        (SaclPresent && !SetSecurityDescriptorSacl(&Sd, TRUE, NewSacl ? NewSacl : OldSacl, FALSE)))
    {
        ErrorCode = GetLastError();
        goto Cleanup;
    }

    MakeSelfRelativeSD(&Sd, NULL, &Size);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        ErrorCode = GetLastError();
        goto Cleanup;
    }

    Result = LocalAlloc(LMEM_FIXED, Size);
    if (!Result)
    {
        ErrorCode = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    if (!MakeSelfRelativeSD(&Sd, Result, &Size))
    {
        ErrorCode = GetLastError();
        LocalFree(Result);
        goto Cleanup;
    }

    *pNewSD = Result;
    *pSizeNewSD = Size;
    ErrorCode = ERROR_SUCCESS;

Cleanup:
    if (NewDacl)
        LocalFree(NewDacl);
    if (NewSacl)
        LocalFree(NewSacl);
    if (OwnerAlloc)
        LocalFree(OwnerAlloc);
    if (GroupAlloc)
        LocalFree(GroupAlloc);
    return ErrorCode;
}


/*
 * @unimplemented
 */
DWORD
WINAPI
BuildSecurityDescriptorA(IN PTRUSTEE_A pOwner  OPTIONAL,
                         IN PTRUSTEE_A pGroup  OPTIONAL,
                         IN ULONG cCountOfAccessEntries,
                         IN PEXPLICIT_ACCESS_A pListOfAccessEntries  OPTIONAL,
                         IN ULONG cCountOfAuditEntries,
                         IN PEXPLICIT_ACCESS_A pListOfAuditEntries  OPTIONAL,
                         IN PSECURITY_DESCRIPTOR pOldSD  OPTIONAL,
                         OUT PULONG pSizeNewSD,
                         OUT PSECURITY_DESCRIPTOR* pNewSD)
{
    UNIMPLEMENTED;
    return FALSE;
}

/* EOF */
