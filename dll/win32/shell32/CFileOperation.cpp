/*
 * PROJECT:     ReactOS shell32
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Vista+ IFileOperation implementation (CLSID_FileOperation)
 */

#include "precomp.h"

WINE_DEFAULT_DEBUG_CHANNEL(shell);

/* {3AD05575-8857-4850-9277-11B85BDB8E09} */
const CLSID CLSID_FileOperation =
    {0x3ad05575, 0x8857, 0x4850, {0x92, 0x77, 0x11, 0xb8, 0x5b, 0xdb, 0x8e, 0x09}};

static LPWSTR FoDupStr(LPCWSTR src)
{
    if (!src)
        return NULL;
    SIZE_T cb = (wcslen(src) + 1) * sizeof(WCHAR);
    LPWSTR dst = (LPWSTR)HeapAlloc(GetProcessHeap(), 0, cb);
    if (dst)
        CopyMemory(dst, src, cb);
    return dst;
}

static BOOL FoMakeUniquePath(LPCWSTR dir, LPCWSTR name, LPWSTR outPath, SIZE_T cchOut)
{
    WCHAR base[MAX_PATH];
    WCHAR ext[MAX_PATH];
    WCHAR candidate[MAX_PATH];

    if (!PathCombineW(candidate, dir, name))
        return FALSE;

    if (GetFileAttributesW(candidate) == INVALID_FILE_ATTRIBUTES)
    {
        lstrcpynW(outPath, candidate, (int)cchOut);
        return TRUE;
    }

    LPCWSTR pExt = PathFindExtensionW(name);
    lstrcpynW(ext, pExt ? pExt : L"", _countof(ext));
    SIZE_T baseLen = pExt ? (SIZE_T)(pExt - name) : wcslen(name);
    if (baseLen >= _countof(base))
        baseLen = _countof(base) - 1;
    CopyMemory(base, name, baseLen * sizeof(WCHAR));
    base[baseLen] = 0;

    for (UINT i = 2; i < 10000; i++)
    {
        WCHAR numbered[MAX_PATH];
        wsprintfW(numbered, L"%s (%u)%s", base, i, ext);
        if (PathCombineW(candidate, dir, numbered) &&
            GetFileAttributesW(candidate) == INVALID_FILE_ATTRIBUTES)
        {
            lstrcpynW(outPath, candidate, (int)cchOut);
            return TRUE;
        }
    }
    return FALSE;
}

CFileOperation::CFileOperation()
    : m_dwFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR)
    , m_hwndOwner(NULL)
    , m_bAborted(FALSE)
    , m_dwNextCookie(0)
    , m_pOpHead(NULL)
    , m_pOpTail(NULL)
    , m_pSinks(NULL)
{
}

CFileOperation::~CFileOperation()
{
    ClearOps();
    ClearSinks();
}

void CFileOperation::ClearOps()
{
    QueuedOp *cur = m_pOpHead;
    while (cur)
    {
        QueuedOp *next = cur->next;
        delete cur;
        cur = next;
    }
    m_pOpHead = m_pOpTail = NULL;
}

void CFileOperation::ClearSinks()
{
    SinkNode *cur = m_pSinks;
    while (cur)
    {
        SinkNode *next = cur->next;
        delete cur;
        cur = next;
    }
    m_pSinks = NULL;
}

void CFileOperation::AppendOp(QueuedOp *op)
{
    op->next = NULL;
    if (!m_pOpTail)
        m_pOpHead = m_pOpTail = op;
    else
    {
        m_pOpTail->next = op;
        m_pOpTail = op;
    }
}

HRESULT CFileOperation::RunSHFileOp(UINT wFunc, LPCWSTR pszFrom, LPCWSTR pszTo)
{
    WCHAR szFrom[MAX_PATH + 2];
    WCHAR szTo[MAX_PATH + 2];
    SHFILEOPSTRUCTW shfo;

    ZeroMemory(szFrom, sizeof(szFrom));
    ZeroMemory(szTo, sizeof(szTo));
    ZeroMemory(&shfo, sizeof(shfo));

    lstrcpynW(szFrom, pszFrom, MAX_PATH);
    if (pszTo)
        lstrcpynW(szTo, pszTo, MAX_PATH);

    shfo.hwnd = m_hwndOwner;
    shfo.wFunc = wFunc;
    shfo.pFrom = szFrom;
    shfo.pTo = pszTo ? szTo : NULL;
    shfo.fFlags = (FILEOP_FLAGS)(m_dwFlags & 0xFFFF) | FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;

    int res = SHFileOperationW(&shfo);
    if (shfo.fAnyOperationsAborted)
        m_bAborted = TRUE;
    if (res == 0)
        return S_OK;
    return HRESULT_FROM_WIN32(res);
}

STDMETHODIMP CFileOperation::Advise(IFileOperationProgressSink *pfops, DWORD *pdwCookie)
{
    if (!pfops || !pdwCookie)
        return E_INVALIDARG;

    SinkNode *node = new SinkNode();
    if (!node)
        return E_OUTOFMEMORY;

    node->sink = pfops;
    node->cookie = ++m_dwNextCookie;
    node->next = m_pSinks;
    m_pSinks = node;
    *pdwCookie = node->cookie;
    return S_OK;
}

STDMETHODIMP CFileOperation::Unadvise(DWORD dwCookie)
{
    SinkNode **pp = &m_pSinks;
    while (*pp)
    {
        if ((*pp)->cookie == dwCookie)
        {
            SinkNode *victim = *pp;
            *pp = victim->next;
            delete victim;
            return S_OK;
        }
        pp = &(*pp)->next;
    }
    return E_INVALIDARG;
}

STDMETHODIMP CFileOperation::SetOperationFlags(DWORD dwOperationFlags)
{
    m_dwFlags = dwOperationFlags;
    return S_OK;
}

STDMETHODIMP CFileOperation::SetProgressMessage(LPCWSTR pszMessage)
{
    return S_OK;
}

STDMETHODIMP CFileOperation::SetProgressDialog(IOperationsProgressDialog *popd)
{
    return S_OK;
}

STDMETHODIMP CFileOperation::SetProperties(IPropertyChangeArray *pproparray)
{
    return S_OK;
}

STDMETHODIMP CFileOperation::SetOwnerWindow(HWND hwndOwner)
{
    m_hwndOwner = hwndOwner;
    return S_OK;
}

STDMETHODIMP CFileOperation::ApplyPropertiesToItem(IShellItem *psiItem)
{
    if (!psiItem)
        return E_INVALIDARG;
    return S_OK;
}

STDMETHODIMP CFileOperation::ApplyPropertiesToItems(IUnknown *punkItems)
{
    if (!punkItems)
        return E_INVALIDARG;
    return S_OK;
}

STDMETHODIMP CFileOperation::RenameItem(IShellItem *psiItem, LPCWSTR pszNewName,
                                        IFileOperationProgressSink *pfopsItem)
{
    if (!psiItem || !pszNewName || !*pszNewName)
        return E_INVALIDARG;

    QueuedOp *op = new QueuedOp();
    if (!op)
        return E_OUTOFMEMORY;

    op->type = OP_RENAME;
    op->item = psiItem;
    op->newName = FoDupStr(pszNewName);
    op->itemSink = pfopsItem;
    AppendOp(op);
    return S_OK;
}

STDMETHODIMP CFileOperation::RenameItems(IUnknown *pUnkItems, LPCWSTR pszNewName)
{
    if (!pUnkItems || !pszNewName || !*pszNewName)
        return E_INVALIDARG;
    return QueueItemsFromUnknown(pUnkItems, OP_RENAME, NULL, pszNewName);
}

STDMETHODIMP CFileOperation::MoveItem(IShellItem *psiItem, IShellItem *psiDestinationFolder,
                                      LPCWSTR pszNewName, IFileOperationProgressSink *pfopsItem)
{
    if (!psiItem || !psiDestinationFolder)
        return E_INVALIDARG;

    QueuedOp *op = new QueuedOp();
    if (!op)
        return E_OUTOFMEMORY;

    op->type = OP_MOVE;
    op->item = psiItem;
    op->destFolder = psiDestinationFolder;
    op->newName = FoDupStr(pszNewName);
    op->itemSink = pfopsItem;
    AppendOp(op);
    return S_OK;
}

STDMETHODIMP CFileOperation::MoveItems(IUnknown *punkItems, IShellItem *psiDestinationFolder)
{
    if (!punkItems || !psiDestinationFolder)
        return E_INVALIDARG;
    return QueueItemsFromUnknown(punkItems, OP_MOVE, psiDestinationFolder, NULL);
}

STDMETHODIMP CFileOperation::CopyItem(IShellItem *psiItem, IShellItem *psiDestinationFolder,
                                      LPCWSTR pszCopyName, IFileOperationProgressSink *pfopsItem)
{
    if (!psiItem || !psiDestinationFolder)
        return E_INVALIDARG;

    QueuedOp *op = new QueuedOp();
    if (!op)
        return E_OUTOFMEMORY;

    op->type = OP_COPY;
    op->item = psiItem;
    op->destFolder = psiDestinationFolder;
    op->newName = FoDupStr(pszCopyName);
    op->itemSink = pfopsItem;
    AppendOp(op);
    return S_OK;
}

STDMETHODIMP CFileOperation::CopyItems(IUnknown *punkItems, IShellItem *psiDestinationFolder)
{
    if (!punkItems || !psiDestinationFolder)
        return E_INVALIDARG;
    return QueueItemsFromUnknown(punkItems, OP_COPY, psiDestinationFolder, NULL);
}

STDMETHODIMP CFileOperation::DeleteItem(IShellItem *psiItem, IFileOperationProgressSink *pfopsItem)
{
    if (!psiItem)
        return E_INVALIDARG;

    QueuedOp *op = new QueuedOp();
    if (!op)
        return E_OUTOFMEMORY;

    op->type = OP_DELETE;
    op->item = psiItem;
    op->itemSink = pfopsItem;
    AppendOp(op);
    return S_OK;
}

STDMETHODIMP CFileOperation::DeleteItems(IUnknown *punkItems)
{
    if (!punkItems)
        return E_INVALIDARG;
    return QueueItemsFromUnknown(punkItems, OP_DELETE, NULL, NULL);
}

STDMETHODIMP CFileOperation::NewItem(IShellItem *psiDestinationFolder, DWORD dwFileAttributes,
                                     LPCWSTR pszName, LPCWSTR pszTemplateName,
                                     IFileOperationProgressSink *pfopsItem)
{
    if (!psiDestinationFolder || !pszName || !*pszName)
        return E_INVALIDARG;

    QueuedOp *op = new QueuedOp();
    if (!op)
        return E_OUTOFMEMORY;

    op->type = OP_NEW;
    op->destFolder = psiDestinationFolder;
    op->fileAttributes = dwFileAttributes;
    op->newName = FoDupStr(pszName);
    op->templateName = FoDupStr(pszTemplateName);
    op->itemSink = pfopsItem;
    AppendOp(op);
    return S_OK;
}

HRESULT CFileOperation::QueueItemsFromUnknown(IUnknown *punkItems, OpType type,
                                              IShellItem *psiDest, LPCWSTR pszNewName)
{
    CComPtr<IShellItemArray> pArray;
    CComPtr<IShellItem> pSingle;
    CComPtr<IEnumShellItems> pEnum;
    CComPtr<IDataObject> pDataObj;
    HRESULT hr;

    if (SUCCEEDED(punkItems->QueryInterface(IID_PPV_ARG(IShellItemArray, &pArray))))
    {
        DWORD count = 0;
        hr = pArray->GetCount(&count);
        if (FAILED(hr))
            return hr;
        for (DWORD i = 0; i < count; i++)
        {
            CComPtr<IShellItem> item;
            if (SUCCEEDED(pArray->GetItemAt(i, &item)) && item)
            {
                if (type == OP_MOVE) MoveItem(item, psiDest, pszNewName, NULL);
                else if (type == OP_COPY) CopyItem(item, psiDest, pszNewName, NULL);
                else if (type == OP_DELETE) DeleteItem(item, NULL);
                else if (type == OP_RENAME) RenameItem(item, pszNewName, NULL);
            }
        }
        return S_OK;
    }

    if (SUCCEEDED(punkItems->QueryInterface(IID_PPV_ARG(IShellItem, &pSingle))))
    {
        if (type == OP_MOVE) return MoveItem(pSingle, psiDest, pszNewName, NULL);
        if (type == OP_COPY) return CopyItem(pSingle, psiDest, pszNewName, NULL);
        if (type == OP_DELETE) return DeleteItem(pSingle, NULL);
        if (type == OP_RENAME) return RenameItem(pSingle, pszNewName, NULL);
        return E_INVALIDARG;
    }

    if (SUCCEEDED(punkItems->QueryInterface(IID_PPV_ARG(IEnumShellItems, &pEnum))))
    {
        IShellItem *item = NULL;
        ULONG fetched = 0;
        while (pEnum->Next(1, &item, &fetched) == S_OK && fetched == 1 && item)
        {
            if (type == OP_MOVE) MoveItem(item, psiDest, pszNewName, NULL);
            else if (type == OP_COPY) CopyItem(item, psiDest, pszNewName, NULL);
            else if (type == OP_DELETE) DeleteItem(item, NULL);
            else if (type == OP_RENAME) RenameItem(item, pszNewName, NULL);
            item->Release();
            item = NULL;
        }
        return S_OK;
    }

    if (SUCCEEDED(punkItems->QueryInterface(IID_PPV_ARG(IDataObject, &pDataObj))))
    {
        hr = SHCreateShellItemArrayFromDataObject(pDataObj, IID_PPV_ARG(IShellItemArray, &pArray));
        if (SUCCEEDED(hr) && pArray)
            return QueueItemsFromUnknown(pArray, type, psiDest, pszNewName);
        return hr;
    }

    return E_NOINTERFACE;
}

HRESULT CFileOperation::ExecuteOp(QueuedOp *op)
{
    HRESULT hr = S_OK;
    CComHeapPtr<WCHAR> pszSrc;
    CComHeapPtr<WCHAR> pszDstDir;
    WCHAR szDst[MAX_PATH];
    CComPtr<IShellItem> pCreated;

    if (op->item)
    {
        hr = op->item->GetDisplayName(SIGDN_FILESYSPATH, &pszSrc);
        if (FAILED(hr))
        {
            ERR("CFileOperation: source GetDisplayName failed: 0x%08x\n", hr);
            return hr;
        }
    }

    if (op->destFolder)
    {
        hr = op->destFolder->GetDisplayName(SIGDN_FILESYSPATH, &pszDstDir);
        if (FAILED(hr))
        {
            ERR("CFileOperation: destFolder GetDisplayName failed: 0x%08x\n", hr);
            return hr;
        }
    }

    /* Pre-operation sink notifications */
    switch (op->type)
    {
        case OP_RENAME:
            if (op->itemSink && FAILED(hr = op->itemSink->PreRenameItem(m_dwFlags, op->item, op->newName)))
                return hr;
            for (SinkNode *s = m_pSinks; s; s = s->next)
                if (FAILED(hr = s->sink->PreRenameItem(m_dwFlags, op->item, op->newName)))
                    return hr;
            break;
        case OP_MOVE:
            if (op->itemSink && FAILED(hr = op->itemSink->PreMoveItem(m_dwFlags, op->item, op->destFolder, op->newName)))
                return hr;
            for (SinkNode *s = m_pSinks; s; s = s->next)
                if (FAILED(hr = s->sink->PreMoveItem(m_dwFlags, op->item, op->destFolder, op->newName)))
                    return hr;
            break;
        case OP_COPY:
            if (op->itemSink && FAILED(hr = op->itemSink->PreCopyItem(m_dwFlags, op->item, op->destFolder, op->newName)))
                return hr;
            for (SinkNode *s = m_pSinks; s; s = s->next)
                if (FAILED(hr = s->sink->PreCopyItem(m_dwFlags, op->item, op->destFolder, op->newName)))
                    return hr;
            break;
        case OP_DELETE:
            if (op->itemSink && FAILED(hr = op->itemSink->PreDeleteItem(m_dwFlags, op->item)))
                return hr;
            for (SinkNode *s = m_pSinks; s; s = s->next)
                if (FAILED(hr = s->sink->PreDeleteItem(m_dwFlags, op->item)))
                    return hr;
            break;
        case OP_NEW:
            if (op->itemSink && FAILED(hr = op->itemSink->PreNewItem(m_dwFlags, op->destFolder, op->newName)))
                return hr;
            for (SinkNode *s = m_pSinks; s; s = s->next)
                if (FAILED(hr = s->sink->PreNewItem(m_dwFlags, op->destFolder, op->newName)))
                    return hr;
            break;
    }

    /* Perform filesystem action */
    szDst[0] = 0;
    if (op->type == OP_RENAME || op->type == OP_MOVE)
    {
        WCHAR szDir[MAX_PATH];
        LPCWSTR leaf;

        if (op->type == OP_RENAME)
        {
            lstrcpynW(szDir, pszSrc, _countof(szDir));
            PathRemoveFileSpecW(szDir);
            leaf = op->newName;
        }
        else
        {
            lstrcpynW(szDir, pszDstDir, _countof(szDir));
            leaf = (op->newName && op->newName[0]) ? op->newName : PathFindFileNameW(pszSrc);
        }

        if (m_dwFlags & FOF_RENAMEONCOLLISION)
        {
            if (!FoMakeUniquePath(szDir, leaf, szDst, _countof(szDst)))
                hr = E_FAIL;
        }
        else if (!PathCombineW(szDst, szDir, leaf))
        {
            hr = E_INVALIDARG;
        }

        if (SUCCEEDED(hr))
        {
            if (wcscmp(pszSrc, szDst) == 0)
            {
                hr = S_OK;
            }
            else if (lstrcmpiW(pszSrc, szDst) == 0)
            {
                /* Case-only rename on FAT/NTFS */
                if (!MoveFileW(pszSrc, szDst))
                    hr = HRESULT_FROM_WIN32(GetLastError());
            }
            else
            {
                DWORD dstAttr = GetFileAttributesW(szDst);
                BOOL ok = MoveFileExW(pszSrc, szDst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
                if (!ok)
                {
                    DWORD err = GetLastError();
                    if (dstAttr != INVALID_FILE_ATTRIBUTES && !(dstAttr & FILE_ATTRIBUTE_DIRECTORY))
                    {
                        SetFileAttributesW(szDst, FILE_ATTRIBUTE_NORMAL);
                        DeleteFileW(szDst);
                        ok = MoveFileExW(pszSrc, szDst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
                        if (!ok)
                            err = GetLastError();
                    }
                    if (!ok && err == ERROR_NOT_SAME_DEVICE)
                    {
                        hr = RunSHFileOp(FO_MOVE, pszSrc, szDst);
                    }
                    else if (!ok)
                    {
                        WARN("CFileOperation: MoveFileExW(%s -> %s) failed err=%u\n",
                             debugstr_w(pszSrc), debugstr_w(szDst), err);
                        hr = HRESULT_FROM_WIN32(err);
                    }
                }
            }
        }

        if (SUCCEEDED(hr))
            SHCreateItemFromParsingName(szDst, NULL, IID_PPV_ARG(IShellItem, &pCreated));
    }
    else if (op->type == OP_COPY)
    {
        LPCWSTR leaf = (op->newName && op->newName[0]) ? op->newName : PathFindFileNameW(pszSrc);
        if (m_dwFlags & FOF_RENAMEONCOLLISION)
        {
            if (!FoMakeUniquePath(pszDstDir, leaf, szDst, _countof(szDst)))
                hr = E_FAIL;
        }
        else if (!PathCombineW(szDst, pszDstDir, leaf))
        {
            hr = E_INVALIDARG;
        }

        if (SUCCEEDED(hr))
        {
            DWORD srcAttr = GetFileAttributesW(pszSrc);
            if (srcAttr != INVALID_FILE_ATTRIBUTES && (srcAttr & FILE_ATTRIBUTE_DIRECTORY))
            {
                hr = RunSHFileOp(FO_COPY, pszSrc, szDst);
            }
            else if (!CopyFileW(pszSrc, szDst, FALSE))
            {
                hr = HRESULT_FROM_WIN32(GetLastError());
            }
        }

        if (SUCCEEDED(hr))
            SHCreateItemFromParsingName(szDst, NULL, IID_PPV_ARG(IShellItem, &pCreated));
    }
    else if (op->type == OP_DELETE)
    {
        DWORD srcAttr = GetFileAttributesW(pszSrc);
        if (srcAttr == INVALID_FILE_ATTRIBUTES)
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
        }
        else if ((m_dwFlags & FOF_ALLOWUNDO) || (srcAttr & FILE_ATTRIBUTE_DIRECTORY))
        {
            hr = RunSHFileOp(FO_DELETE, pszSrc, NULL);
        }
        else
        {
            if (!DeleteFileW(pszSrc))
            {
                DWORD err = GetLastError();
                if (err == ERROR_ACCESS_DENIED && (srcAttr & FILE_ATTRIBUTE_READONLY))
                {
                    SetFileAttributesW(pszSrc, srcAttr & ~FILE_ATTRIBUTE_READONLY);
                    if (DeleteFileW(pszSrc))
                        err = ERROR_SUCCESS;
                    else
                        err = GetLastError();
                }
                if (err != ERROR_SUCCESS)
                    hr = HRESULT_FROM_WIN32(err);
            }
        }
    }
    else if (op->type == OP_NEW)
    {
        if (!PathCombineW(szDst, pszDstDir, op->newName))
            hr = E_INVALIDARG;
        else if (op->fileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (!CreateDirectoryW(szDst, NULL))
                hr = HRESULT_FROM_WIN32(GetLastError());
        }
        else if (op->templateName && op->templateName[0] && CopyFileW(op->templateName, szDst, FALSE))
        {
            hr = S_OK;
        }
        else
        {
            HANDLE hFile = CreateFileW(szDst, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                                       op->fileAttributes ? op->fileAttributes : FILE_ATTRIBUTE_NORMAL, NULL);
            if (hFile == INVALID_HANDLE_VALUE)
                hr = HRESULT_FROM_WIN32(GetLastError());
            else
                CloseHandle(hFile);
        }

        if (SUCCEEDED(hr))
            SHCreateItemFromParsingName(szDst, NULL, IID_PPV_ARG(IShellItem, &pCreated));
    }

    /* Post-operation sink notifications */
    switch (op->type)
    {
        case OP_RENAME:
            if (op->itemSink)
                op->itemSink->PostRenameItem(m_dwFlags, op->item, op->newName, hr, pCreated);
            for (SinkNode *s = m_pSinks; s; s = s->next)
                s->sink->PostRenameItem(m_dwFlags, op->item, op->newName, hr, pCreated);
            break;
        case OP_MOVE:
            if (op->itemSink)
                op->itemSink->PostMoveItem(m_dwFlags, op->item, op->destFolder, op->newName, hr, pCreated);
            for (SinkNode *s = m_pSinks; s; s = s->next)
                s->sink->PostMoveItem(m_dwFlags, op->item, op->destFolder, op->newName, hr, pCreated);
            break;
        case OP_COPY:
            if (op->itemSink)
                op->itemSink->PostCopyItem(m_dwFlags, op->item, op->destFolder, op->newName, hr, pCreated);
            for (SinkNode *s = m_pSinks; s; s = s->next)
                s->sink->PostCopyItem(m_dwFlags, op->item, op->destFolder, op->newName, hr, pCreated);
            break;
        case OP_DELETE:
            if (op->itemSink)
                op->itemSink->PostDeleteItem(m_dwFlags, op->item, hr, NULL);
            for (SinkNode *s = m_pSinks; s; s = s->next)
                s->sink->PostDeleteItem(m_dwFlags, op->item, hr, NULL);
            break;
        case OP_NEW:
            if (op->itemSink)
                op->itemSink->PostNewItem(m_dwFlags, op->destFolder, op->newName, op->templateName, op->fileAttributes, hr, pCreated);
            for (SinkNode *s = m_pSinks; s; s = s->next)
                s->sink->PostNewItem(m_dwFlags, op->destFolder, op->newName, op->templateName, op->fileAttributes, hr, pCreated);
            break;
    }

    return hr;
}

STDMETHODIMP CFileOperation::PerformOperations()
{
    HRESULT hrOverall = S_OK;
    m_bAborted = FALSE;

    for (SinkNode *s = m_pSinks; s; s = s->next)
    {
        HRESULT hrStart = s->sink->StartOperations();
        if (FAILED(hrStart))
        {
            m_bAborted = TRUE;
            ClearOps();
            return hrStart;
        }
    }

    for (QueuedOp *op = m_pOpHead; op; op = op->next)
    {
        HRESULT hr = ExecuteOp(op);
        if (FAILED(hr))
        {
            if (SUCCEEDED(hrOverall))
                hrOverall = hr;
            if (hr == E_ABORT || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
            {
                m_bAborted = TRUE;
                break;
            }
        }
    }

    ClearOps();

    for (SinkNode *s = m_pSinks; s; s = s->next)
        s->sink->FinishOperations(hrOverall);

    return hrOverall;
}

STDMETHODIMP CFileOperation::GetAnyOperationsAborted(BOOL *pfAnyOperationsAborted)
{
    if (!pfAnyOperationsAborted)
        return E_INVALIDARG;
    *pfAnyOperationsAborted = m_bAborted;
    return S_OK;
}
