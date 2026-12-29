/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Access token ajusting Groups/Privileges support routines
 * COPYRIGHT:   Copyright David Welch <welch@cwcom.net>
 *              Copyright 2021-2022 George Bișoc <george.bisoc@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* PRIVATE TYPES **************************************************************/

/* A change that a call is about to make in a token */
typedef struct _SEP_TOKEN_CHANGE
{
    ULONG Index;
    ULONG Attributes;
} SEP_TOKEN_CHANGE, *PSEP_TOKEN_CHANGE;

/* PRIVATE FUNCTIONS *********************************************************/

/**
 * @brief
 * Removes a certain amount of privileges of a token based upon the request
 * by the caller.
 *
 * @param[in,out] Token
 * Token handle where the privileges are about to be modified.
 *
 * @param[in] DisableAllPrivileges
 * If set to TRUE, the function disables all the privileges.
 *
 * @param[in] NewState
 * A new list of privileges that the function will use it accordingly to
 * either disable or enable the said privileges and change them.
 *
 * @param[in] NewStateCount
 * The new total number count of privileges.
 *
 * @param[out] PreviousState
 * If specified, the function will return the previous state list of privileges.
 *
 * @param[in] ApplyChanges
 * If set to TRUE, the function will immediatelly apply the changes onto the
 * token's privileges.
 *
 * @param[out] ChangedPrivileges
 * The returned count number of changed privileges.
 *
 * @param[out] ChangesMade
 * If TRUE, the function has made changes to the token's privileges. FALSE
 * otherwise.
 *
 * @return
 * Returns STATUS_SUCCESS if the function has successfully changed the list
 * of privileges. STATUS_NOT_ALL_ASSIGNED is returned if not every privilege
 * has been changed.
 */
static
NTSTATUS
SepAdjustPrivileges(
    _Inout_ PTOKEN Token,
    _In_ BOOLEAN DisableAllPrivileges,
    _In_opt_ PLUID_AND_ATTRIBUTES NewState,
    _In_ ULONG NewStateCount,
    _Out_opt_ PTOKEN_PRIVILEGES PreviousState,
    _In_ BOOLEAN ApplyChanges,
    _Out_ PULONG ChangedPrivileges,
    _Out_ PBOOLEAN ChangesMade)
{
    ULONG i, j, PrivilegeCount, ChangeCount, NewAttributes;

    PAGED_CODE();

    /* Count the found privileges and those that need to be changed */
    PrivilegeCount = 0;
    ChangeCount = 0;
    *ChangesMade = FALSE;

    /* Loop all privileges in the token */
    for (i = 0; i < Token->PrivilegeCount; i++)
    {
        /* Shall all of them be disabled? */
        if (DisableAllPrivileges)
        {
            /* The new attributes are the old ones, but disabled */
            NewAttributes = Token->Privileges[i].Attributes & ~SE_PRIVILEGE_ENABLED;
        }
        else
        {
            /* Otherwise loop all provided privileges */
            for (j = 0; j < NewStateCount; j++)
            {
                /* Check if this is the LUID we are looking for */
                if (RtlEqualLuid(&Token->Privileges[i].Luid, &NewState[j].Luid))
                {
                    DPRINT("Found privilege\n");

                    /* Copy SE_PRIVILEGE_ENABLED | SE_PRIVILEGE_REMOVED */
                    NewAttributes = NewState[j].Attributes;
                    NewAttributes &= (SE_PRIVILEGE_ENABLED | SE_PRIVILEGE_REMOVED);
                    NewAttributes |= Token->Privileges[i].Attributes & ~SE_PRIVILEGE_ENABLED;

                    /* Stop looking */
                    break;
                }
            }

            /* Check if we didn't find the privilege */
            if (j == NewStateCount)
            {
                /* Continue with the token's next privilege */
                continue;
            }
        }

        /* We found a privilege, count it */
        PrivilegeCount++;

        /* Does the privilege need to be changed? */
        if (Token->Privileges[i].Attributes != NewAttributes)
        {
            /* Does the caller want the old privileges? */
            if (PreviousState != NULL)
            {
                /* Copy the old privilege */
                PreviousState->Privileges[ChangeCount] = Token->Privileges[i];
            }

            /* Does the caller want to apply the changes? */
            if (ApplyChanges)
            {
                /* Shall we remove the privilege? */
                if (NewAttributes & SE_PRIVILEGE_REMOVED)
                {
                    /* Set the token as disabled and update flags for it */
                    Token->Privileges[i].Attributes &= ~SE_PRIVILEGE_ENABLED;
                    SepUpdateSinglePrivilegeFlagToken(Token, i);

                    /* Remove the privilege */
                    SepRemovePrivilegeToken(Token, i);

                    *ChangesMade = TRUE;

                    /* Fix the running index and continue with next one */
                    i--;
                    continue;
                }

                /* Set the new attributes and update flags */
                Token->Privileges[i].Attributes = NewAttributes;
                SepUpdateSinglePrivilegeFlagToken(Token, i);
                *ChangesMade = TRUE;
            }

            /* Increment the change count */
            ChangeCount++;
        }
    }

    /* Set the number of saved privileges */
    if (PreviousState != NULL)
        PreviousState->PrivilegeCount = ChangeCount;

    /* Return the number of changed privileges */
    *ChangedPrivileges = ChangeCount;

    /* Check if we missed some */
    if (!DisableAllPrivileges && (PrivilegeCount < NewStateCount))
    {
        return STATUS_NOT_ALL_ASSIGNED;
    }

    return STATUS_SUCCESS;
}

/* SYSTEM CALLS ***************************************************************/

/**
 * @brief
 * Removes a certain amount of privileges of a token based upon the request
 * by the caller.
 *
 * @param[in,out] Token
 * Token handle where the privileges are about to be modified.
 *
 * @param[in] DisableAllPrivileges
 * If set to TRUE, the function disables all the privileges.
 *
 * @param[in] NewState
 * A new list of privileges that the function will use it accordingly to
 * either disable or enable the said privileges and change them.
 *
 * @param[in] NewStateCount
 * The new total number count of privileges.
 *
 * @param[out] PreviousState
 * If specified, the function will return the previous state list of privileges.
 *
 * @param[in] ApplyChanges
 * If set to TRUE, the function will immediatelly apply the changes onto the
 * token's privileges.
 *
 * @param[out] ChangedPrivileges
 * The returned count number of changed privileges.
 *
 * @param[out] ChangesMade
 * If TRUE, the function has made changes to the token's privileges. FALSE
 * otherwise.
 *
 * @return
 * Returns STATUS_SUCCESS if the function has successfully changed the list
 * of privileges. STATUS_NOT_ALL_ASSIGNED is returned if not every privilege
 * has been changed.
 */
_Must_inspect_result_
__kernel_entry
NTSTATUS
NTAPI
NtAdjustPrivilegesToken(
    _In_ HANDLE TokenHandle,
    _In_ BOOLEAN DisableAllPrivileges,
    _In_opt_ PTOKEN_PRIVILEGES NewState,
    _In_ ULONG BufferLength,
    _Out_writes_bytes_to_opt_(BufferLength,*ReturnLength)
        PTOKEN_PRIVILEGES PreviousState,
    _When_(PreviousState!=NULL, _Out_) PULONG ReturnLength)
{
    NTSTATUS Status;
    KPROCESSOR_MODE PreviousMode;
    PTOKEN Token;
    PLUID_AND_ATTRIBUTES CapturedPrivileges = NULL;
    ULONG CapturedCount = 0;
    ULONG CapturedLength = 0;
    ULONG NewStateSize = 0;
    ULONG ChangeCount;
    ULONG RequiredLength;
    BOOLEAN ChangesMade = FALSE;

    PAGED_CODE();

    DPRINT("NtAdjustPrivilegesToken() called\n");

    /* Fail, if we do not disable all privileges but NewState is NULL */
    if (DisableAllPrivileges == FALSE && NewState == NULL)
        return STATUS_INVALID_PARAMETER;

    PreviousMode = KeGetPreviousMode();
    if (PreviousMode != KernelMode)
    {
        _SEH2_TRY
        {
            /* Probe NewState */
            if (DisableAllPrivileges == FALSE)
            {
                /* First probe the header */
                ProbeForRead(NewState, sizeof(TOKEN_PRIVILEGES), sizeof(ULONG));

                CapturedCount = NewState->PrivilegeCount;
                NewStateSize = FIELD_OFFSET(TOKEN_PRIVILEGES, Privileges[CapturedCount]);

                ProbeForRead(NewState, NewStateSize, sizeof(ULONG));
            }

            /* Probe PreviousState and ReturnLength */
            if (PreviousState != NULL)
            {
                ProbeForWrite(PreviousState, BufferLength, sizeof(ULONG));
                ProbeForWrite(ReturnLength, sizeof(ULONG), sizeof(ULONG));
            }
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            /* Return the exception code */
            _SEH2_YIELD(return _SEH2_GetExceptionCode());
        }
        _SEH2_END;
    }
    else
    {
        /* This is kernel mode, we trust the caller */
        if (DisableAllPrivileges == FALSE)
            CapturedCount = NewState->PrivilegeCount;
    }

    /* Do we need to capture the new state? */
    if (DisableAllPrivileges == FALSE)
    {
        _SEH2_TRY
        {
            /* Capture the new state array of privileges */
            Status = SeCaptureLuidAndAttributesArray(NewState->Privileges,
                                                     CapturedCount,
                                                     PreviousMode,
                                                     NULL,
                                                     0,
                                                     PagedPool,
                                                     TRUE,
                                                     &CapturedPrivileges,
                                                     &CapturedLength);
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            /* Return the exception code */
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;

        if (!NT_SUCCESS(Status))
            return Status;
    }

    /* Reference the token */
    Status = ObReferenceObjectByHandle(TokenHandle,
                                       TOKEN_ADJUST_PRIVILEGES | (PreviousState != NULL ? TOKEN_QUERY : 0),
                                       SeTokenObjectType,
                                       PreviousMode,
                                       (PVOID*)&Token,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Failed to reference token (Status 0x%lx)\n", Status);

        /* Release the captured privileges */
        if (CapturedPrivileges != NULL)
        {
            SeReleaseLuidAndAttributesArray(CapturedPrivileges,
                                            PreviousMode,
                                            TRUE);
        }

        return Status;
    }

    /* Lock the token */
    SepAcquireTokenLockExclusive(Token);

    /* Count the privileges that need to be changed, do not apply them yet */
    Status = SepAdjustPrivileges(Token,
                                 DisableAllPrivileges,
                                 CapturedPrivileges,
                                 CapturedCount,
                                 NULL,
                                 FALSE,
                                 &ChangeCount,
                                 &ChangesMade);

    /* Check if the caller asked for the previous state */
    if (PreviousState != NULL)
    {
        /* Calculate the required length */
        RequiredLength = FIELD_OFFSET(TOKEN_PRIVILEGES, Privileges[ChangeCount]);

        /* Try to return the required buffer length */
        _SEH2_TRY
        {
            *ReturnLength = RequiredLength;
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            /* Do cleanup and return the exception code */
            Status = _SEH2_GetExceptionCode();
            _SEH2_YIELD(goto Cleanup);
        }
        _SEH2_END;

        /* Fail, if the buffer length is smaller than the required length */
        if (BufferLength < RequiredLength)
        {
            Status = STATUS_BUFFER_TOO_SMALL;
            goto Cleanup;
        }
    }

    /* Now enter SEH, since we might return the old privileges */
    _SEH2_TRY
    {
        /* This time apply the changes */
        Status = SepAdjustPrivileges(Token,
                                     DisableAllPrivileges,
                                     CapturedPrivileges,
                                     CapturedCount,
                                     PreviousState,
                                     TRUE,
                                     &ChangeCount,
                                     &ChangesMade);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        /* Do cleanup and return the exception code */
        Status = _SEH2_GetExceptionCode();
        ChangesMade = TRUE; // Force write.
        _SEH2_YIELD(goto Cleanup);
    }
    _SEH2_END;

Cleanup:
    /* Touch the token if we made changes */
    if (ChangesMade)
        ExAllocateLocallyUniqueId(&Token->ModifiedId);

    /* Unlock and dereference the token */
    SepReleaseTokenLock(Token);
    ObDereferenceObject(Token);

    /* Release the captured privileges */
    if (CapturedPrivileges != NULL)
    {
        SeReleaseLuidAndAttributesArray(CapturedPrivileges,
                                        PreviousMode,
                                        TRUE);
    }

    DPRINT("NtAdjustPrivilegesToken() done\n");
    return Status;
}

/**
 * @brief
 * Changes the list of groups by enabling or disabling them
 * in an access token. Unlike NtAdjustPrivilegesToken,
 * this API routine does not remove groups.
 *
 * @param[in] TokenHandle
 * Token handle where the list of groups SID are to be adjusted.
 * The access token must have TOKEN_ADJUST_GROUPS access right
 * in order to change the groups in a token. The token must also
 * have TOKEN_QUERY access right if the caller requests the previous
 * states of groups list, that is, PreviousState is not NULL.
 *
 * @param[in] ResetToDefault
 * If set to TRUE, the function resets the list of groups to default
 * enabled and disabled states. NewState is ignored in this case.
 * Otherwise if the parameter is set to FALSE, the function expects
 * a new list of groups from NewState to be adjusted within the token.
 *
 * @param[in] NewState
 * A new list of groups SID that the function will use it accordingly to
 * modify the current list of groups SID of a token.
 *
 * @param[in] BufferLength
 * The length size of the buffer that is pointed by the NewState parameter
 * argument, in bytes.
 *
 * @param[out] PreviousState
 * If specified, the function will return to the caller the old list of groups
 * SID. If this parameter is NULL, ReturnLength must also be NULL.
 *
 * @param[out] ReturnLength
 * If specified, the function will return the total size length of the old list
 * of groups SIDs, in bytes.
 *
 * @return
 * STATUS_SUCCESS is returned if the function has successfully adjusted the
 * token's groups. STATUS_INVALID_PARAMETER is returned if the caller has
 * submitted one or more invalid parameters, that is, the caller didn't want
 * to reset the groups to default state but no NewState argument list has been
 * provided. STATUS_BUFFER_TOO_SMALL is returned if the buffer length given
 * by the caller is smaller than the required length size. A failure NTSTATUS
 * code is returned otherwise.
 */
NTSTATUS
NTAPI
NtAdjustGroupsToken(
    _In_ HANDLE TokenHandle,
    _In_ BOOLEAN ResetToDefault,
    _In_opt_ PTOKEN_GROUPS NewState,
    _In_opt_ ULONG BufferLength,
    _Out_writes_bytes_to_opt_(BufferLength, *ReturnLength) PTOKEN_GROUPS PreviousState,
    _When_(PreviousState != NULL, _Out_) PULONG ReturnLength)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    ACCESS_MASK Required = TOKEN_ADJUST_GROUPS;
    PSID_AND_ATTRIBUTES Request = NULL;
    PSEP_TOKEN_CHANGE Changes = NULL;
    BOOLEAN AllAssigned = TRUE;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG CapturedLength = 0;
    ULONG RequestCount = 0;
    ULONG ChangeCount = 0;
    ULONG SidsLength = 0;
    ULONG MaxChanges;
    ULONG Needed;
    ULONG Index;
    ULONG Entry;
    PTOKEN Token;
    PUCHAR Cursor;

    PAGED_CODE();

    if (!ResetToDefault && NewState == NULL) return STATUS_INVALID_PARAMETER;

    if (PreviousState != NULL) Required |= TOKEN_QUERY;

    if (PreviousMode != KernelMode)
    {
        _SEH2_TRY
        {
            if (PreviousState != NULL)
            {
                ProbeForWrite(PreviousState,
                              BufferLength,
                              TYPE_ALIGNMENT(TOKEN_GROUPS));
            }

            if (ReturnLength != NULL) ProbeForWriteUlong(ReturnLength);

            if (!ResetToDefault)
            {
                ProbeForRead(NewState,
                             FIELD_OFFSET(TOKEN_GROUPS, Groups),
                             TYPE_ALIGNMENT(TOKEN_GROUPS));
                RequestCount = NewState->GroupCount;
            }
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;

        if (!NT_SUCCESS(Status)) return Status;
    }
    else if (!ResetToDefault)
    {
        RequestCount = NewState->GroupCount;
    }

    Status = ObReferenceObjectByHandle(TokenHandle,
                                       Required,
                                       SeTokenObjectType,
                                       PreviousMode,
                                       (PVOID *)&Token,
                                       NULL);
    if (!NT_SUCCESS(Status)) return Status;

    if (!ResetToDefault && RequestCount != 0)
    {
        /* The identifiers arrive as pointers into the caller's memory, so the
         * whole array is taken out of it before the token is touched */
        Status = SeCaptureSidAndAttributesArray(NewState->Groups,
                                                RequestCount,
                                                PreviousMode,
                                                NULL,
                                                0,
                                                PagedPool,
                                                TRUE,
                                                &Request,
                                                &CapturedLength);
        if (!NT_SUCCESS(Status))
        {
            ObDereferenceObject(Token);
            return Status;
        }
    }

    SepAcquireTokenLockExclusive(Token);

    /* Entry zero is the user, so at most everything after it can change */
    MaxChanges = ResetToDefault ? Token->UserAndGroupCount : RequestCount;
    if (MaxChanges != 0)
    {
        Changes = ExAllocatePoolWithTag(PagedPool,
                                        (SIZE_T)MaxChanges * sizeof(SEP_TOKEN_CHANGE),
                                        TAG_SE);
        if (Changes == NULL)
        {
            SepReleaseTokenLock(Token);
            if (Request != NULL)
                SeReleaseSidAndAttributesArray(Request, PreviousMode, TRUE);
            ObDereferenceObject(Token);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }

    if (ResetToDefault)
    {
        for (Index = 1; Index < Token->UserAndGroupCount; Index++)
        {
            ULONG Attributes = Token->UserAndGroups[Index].Attributes;
            ULONG Wanted = Attributes & ~SE_GROUP_ENABLED;

            if ((Attributes & SE_GROUP_ENABLED_BY_DEFAULT) &&
                !(Attributes & SE_GROUP_USE_FOR_DENY_ONLY))
            {
                Wanted |= SE_GROUP_ENABLED;
            }

            if (Wanted == Attributes) continue;

            Changes[ChangeCount].Index = Index;
            Changes[ChangeCount].Attributes = Wanted;
            ChangeCount++;
        }
    }
    else
    {
        for (Entry = 0; Entry < RequestCount; Entry++)
        {
            BOOLEAN Found = FALSE;

            for (Index = 1; Index < Token->UserAndGroupCount; Index++)
            {
                ULONG Attributes = Token->UserAndGroups[Index].Attributes;

                if (!RtlEqualSid(Token->UserAndGroups[Index].Sid,
                                 Request[Entry].Sid))
                {
                    continue;
                }

                Found = TRUE;

                /* A group the token must always carry cannot be turned off */
                if ((Attributes & SE_GROUP_MANDATORY) &&
                    !(Request[Entry].Attributes & SE_GROUP_ENABLED))
                {
                    SepReleaseTokenLock(Token);
                    ExFreePoolWithTag(Changes, TAG_SE);
                    SeReleaseSidAndAttributesArray(Request, PreviousMode, TRUE);
                    ObDereferenceObject(Token);
                    return STATUS_CANT_DISABLE_MANDATORY;
                }

                if ((Attributes & SE_GROUP_USE_FOR_DENY_ONLY) &&
                    (Request[Entry].Attributes & SE_GROUP_ENABLED))
                {
                    SepReleaseTokenLock(Token);
                    ExFreePoolWithTag(Changes, TAG_SE);
                    SeReleaseSidAndAttributesArray(Request, PreviousMode, TRUE);
                    ObDereferenceObject(Token);
                    return STATUS_CANT_ENABLE_DENY_ONLY;
                }

                Changes[ChangeCount].Index = Index;

                if (Request[Entry].Attributes & SE_GROUP_ENABLED)
                    Changes[ChangeCount].Attributes = Attributes | SE_GROUP_ENABLED;
                else
                    Changes[ChangeCount].Attributes = Attributes & ~SE_GROUP_ENABLED;

                ChangeCount++;
                break;
            }

            if (!Found) AllAssigned = FALSE;
        }
    }

    /* The answer carries the identifiers themselves, not pointers into the
     * token, so it needs room for them after the array */
    for (Index = 0; Index < ChangeCount; Index++)
    {
        SidsLength += (ULONG)RtlLengthSid(
            Token->UserAndGroups[Changes[Index].Index].Sid);
    }

    Needed = (ULONG)(FIELD_OFFSET(TOKEN_GROUPS, Groups) +
                     (SIZE_T)ChangeCount * sizeof(SID_AND_ATTRIBUTES) +
                     SidsLength);

    if (PreviousState != NULL && BufferLength < Needed)
    {
        SepReleaseTokenLock(Token);

        if (Changes != NULL) ExFreePoolWithTag(Changes, TAG_SE);
        if (Request != NULL)
            SeReleaseSidAndAttributesArray(Request, PreviousMode, TRUE);
        ObDereferenceObject(Token);

        if (ReturnLength != NULL)
        {
            _SEH2_TRY
            {
                *ReturnLength = Needed;
            }
            _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
            {
            }
            _SEH2_END;
        }

        return STATUS_BUFFER_TOO_SMALL;
    }

    if (PreviousState != NULL)
    {
        _SEH2_TRY
        {
            PreviousState->GroupCount = ChangeCount;

            Cursor = (PUCHAR)PreviousState +
                     FIELD_OFFSET(TOKEN_GROUPS, Groups) +
                     (SIZE_T)ChangeCount * sizeof(SID_AND_ATTRIBUTES);

            for (Index = 0; Index < ChangeCount; Index++)
            {
                PSID_AND_ATTRIBUTES Group =
                    &Token->UserAndGroups[Changes[Index].Index];
                ULONG Length = (ULONG)RtlLengthSid(Group->Sid);

                RtlCopyMemory(Cursor, Group->Sid, Length);

                PreviousState->Groups[Index].Sid = (PSID)Cursor;
                PreviousState->Groups[Index].Attributes = Group->Attributes;

                Cursor += Length;
            }
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;

        if (!NT_SUCCESS(Status))
        {
            SepReleaseTokenLock(Token);
            if (Changes != NULL) ExFreePoolWithTag(Changes, TAG_SE);
            if (Request != NULL)
                SeReleaseSidAndAttributesArray(Request, PreviousMode, TRUE);
            ObDereferenceObject(Token);
            return Status;
        }
    }

    for (Index = 0; Index < ChangeCount; Index++)
    {
        Token->UserAndGroups[Changes[Index].Index].Attributes =
            Changes[Index].Attributes;
    }

    if (ChangeCount != 0)
    {
        ExAllocateLocallyUniqueId(&Token->ModifiedId);
    }

    SepReleaseTokenLock(Token);

    if (Changes != NULL) ExFreePoolWithTag(Changes, TAG_SE);
    if (Request != NULL)
        SeReleaseSidAndAttributesArray(Request, PreviousMode, TRUE);
    ObDereferenceObject(Token);

    if (ReturnLength != NULL)
    {
        _SEH2_TRY
        {
            *ReturnLength = Needed;
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
        }
        _SEH2_END;
    }

    return AllAssigned ? STATUS_SUCCESS : STATUS_NOT_ALL_ASSIGNED;
}

/* EOF */
