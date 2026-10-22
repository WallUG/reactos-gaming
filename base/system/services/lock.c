/*
 * PROJECT:     ReactOS Service Control Manager
 * LICENSE:     GPL - See COPYING in the top level directory
 * FILE:        base/system/services/lock.c
 * PURPOSE:     User-side Services Start Serialization Lock functions
 * COPYRIGHT:   Copyright 2012 Herm�s B�lusca
 */

/* INCLUDES *****************************************************************/

#include "services.h"

#include <time.h>
#include <accctrl.h>
#include <aclapi.h>

#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

/* The unique user service start lock of the SCM */
static PSTART_LOCK pServiceStartLock = NULL;


/* FUNCTIONS *****************************************************************/

/*
 * NOTE: IsServiceController is TRUE if locked by the
 * Service Control Manager, and FALSE otherwise.
 */
DWORD
ScmAcquireServiceStartLock(IN BOOL IsServiceController,
                           OUT LPSC_RPC_LOCK lpLock)
{
    DWORD dwRequiredSize;
    DWORD dwError = ERROR_SUCCESS;

    *lpLock = NULL;

    /* Lock the service database exclusively */
    ScmLockDatabaseExclusive();

    if (pServiceStartLock != NULL)
    {
        dwError = ERROR_SERVICE_DATABASE_LOCKED;
        goto done;
    }

    /* Allocate a new lock for the database */
    dwRequiredSize = sizeof(START_LOCK);

    pServiceStartLock = HeapAlloc(GetProcessHeap(),
                                  HEAP_ZERO_MEMORY,
                                  dwRequiredSize);
    if (pServiceStartLock == NULL)
    {
        dwError = ERROR_NOT_ENOUGH_MEMORY;
        goto done;
    }

    pServiceStartLock->Tag = LOCK_TAG;
    pServiceStartLock->TimeWhenLocked = (DWORD)time(NULL);
    pServiceStartLock->LockOwnerSid   = NULL;

    if (!IsServiceController)
    {
        /* Impersonate the RPC caller to retrieve his SID */
        RpcImpersonateClient(NULL);

        HANDLE hToken = NULL;
        if (OpenThreadToken(NtCurrentThread(),
                            TOKEN_QUERY,
                            TRUE,
                            &hToken))
        {
            PTOKEN_USER pTokenUser = NULL;
            DWORD cbTokenUser = 0;

            /* First call to get the required size */
            GetTokenInformation(hToken,
                                TokenUser,
                                NULL,
                                0,
                                &cbTokenUser);

            pTokenUser = HeapAlloc(GetProcessHeap(),
                                   HEAP_ZERO_MEMORY,
                                   cbTokenUser);
            if (pTokenUser)
            {
                if (GetTokenInformation(hToken,
                                        TokenUser,
                                        pTokenUser,
                                        cbTokenUser,
                                        &cbTokenUser))
                {
                    DWORD cbSid = RtlLengthSid(pTokenUser->User.Sid);
                    pServiceStartLock->LockOwnerSid = HeapAlloc(GetProcessHeap(),
                                                                HEAP_ZERO_MEMORY,
                                                                cbSid);
                    if (pServiceStartLock->LockOwnerSid)
                    {
                        RtlCopySid(cbSid,
                                   pServiceStartLock->LockOwnerSid,
                                   pTokenUser->User.Sid);
                    }
                }
                HeapFree(GetProcessHeap(), 0, pTokenUser);
            }
            CloseHandle(hToken);
        }

        RpcRevertToSelf();
    }

    *lpLock = (LPSC_RPC_LOCK)pServiceStartLock;

done:
    /* Unlock the service database */
    ScmUnlockDatabase();

    return dwError;
}


DWORD
ScmReleaseServiceStartLock(IN OUT LPSC_RPC_LOCK lpLock)
{
    PSTART_LOCK pStartLock;
    DWORD dwError = ERROR_SUCCESS;

    if (lpLock == NULL)
        return ERROR_INVALID_SERVICE_LOCK;

    pStartLock = (PSTART_LOCK)*lpLock;

    if (pStartLock->Tag != LOCK_TAG)
        return ERROR_INVALID_SERVICE_LOCK;

    /* Lock the service database exclusively */
    ScmLockDatabaseExclusive();

    /* Release the lock handle */
    if ((pStartLock == pServiceStartLock) &&
        (pServiceStartLock != NULL))
    {
        HeapFree(GetProcessHeap(), 0, pServiceStartLock->LockOwnerSid);
        HeapFree(GetProcessHeap(), 0, pServiceStartLock);
        pServiceStartLock = NULL;
        *lpLock = NULL;

        dwError = ERROR_SUCCESS;
    }
    else
    {
        dwError = ERROR_INVALID_SERVICE_LOCK;
    }

    /* Unlock the service database */
    ScmUnlockDatabase();

    return dwError;
}


/*
 * Helper functions for RQueryServiceLockStatusW() and
 * RQueryServiceLockStatusA().
 * We suppose that lpLockStatus points to a valid
 * well-sized buffer.
 */
VOID
ScmQueryServiceLockStatusW(OUT LPQUERY_SERVICE_LOCK_STATUSW lpLockStatus)
{
    /* Lock the service database shared */
    ScmLockDatabaseShared();

    if (pServiceStartLock != NULL)
    {
        lpLockStatus->fIsLocked = TRUE;

        if (pServiceStartLock->LockOwnerSid)
        {
            LPWSTR lpName = (LPWSTR)(lpLockStatus + 1);
            DWORD cchName = MAX_PATH;
            DWORD cchDomain = MAX_PATH;
            SID_NAME_USE snu;
            WCHAR szDomain[MAX_PATH];

            if (LookupAccountSidW(NULL,
                                  pServiceStartLock->LockOwnerSid,
                                  lpName,
                                  &cchName,
                                  szDomain,
                                  &cchDomain,
                                  &snu))
            {
                lpLockStatus->lpLockOwner = lpName;
            }
            else
            {
                lpLockStatus->lpLockOwner = NULL;
            }
        }
        else
        {
            lpLockStatus->lpLockOwner = NULL;
        }

        lpLockStatus->dwLockDuration = (DWORD)time(NULL) - pServiceStartLock->TimeWhenLocked;
    }
    else
    {
        lpLockStatus->fIsLocked = FALSE;

        wcscpy((LPWSTR)(lpLockStatus + 1), L"");
        lpLockStatus->lpLockOwner = (LPWSTR)(ULONG_PTR)sizeof(QUERY_SERVICE_LOCK_STATUSW);

        lpLockStatus->dwLockDuration = 0;
    }

    /* Unlock the service database */
    ScmUnlockDatabase();

    return;
}


VOID
ScmQueryServiceLockStatusA(OUT LPQUERY_SERVICE_LOCK_STATUSA lpLockStatus)
{
    /* Lock the service database shared */
    ScmLockDatabaseShared();

    if (pServiceStartLock != NULL)
    {
        lpLockStatus->fIsLocked = TRUE;

        if (pServiceStartLock->LockOwnerSid)
        {
            LPSTR lpName = (LPSTR)(lpLockStatus + 1);
            DWORD cchName = MAX_PATH;
            DWORD cchDomain = MAX_PATH;
            SID_NAME_USE snu;
            CHAR szDomain[MAX_PATH];

            if (LookupAccountSidA(NULL,
                                  pServiceStartLock->LockOwnerSid,
                                  lpName,
                                  &cchName,
                                  szDomain,
                                  &cchDomain,
                                  &snu))
            {
                lpLockStatus->lpLockOwner = lpName;
            }
            else
            {
                lpLockStatus->lpLockOwner = NULL;
            }
        }
        else
        {
            lpLockStatus->lpLockOwner = NULL;
        }

        lpLockStatus->dwLockDuration = (DWORD)time(NULL) - pServiceStartLock->TimeWhenLocked;
    }
    else
    {
        lpLockStatus->fIsLocked = FALSE;

        strcpy((LPSTR)(lpLockStatus + 1), "");
        lpLockStatus->lpLockOwner = (LPSTR)(ULONG_PTR)sizeof(QUERY_SERVICE_LOCK_STATUSA);

        lpLockStatus->dwLockDuration = 0;
    }

    /* Unlock the service database */
    ScmUnlockDatabase();

    return;
}

/* EOF */
