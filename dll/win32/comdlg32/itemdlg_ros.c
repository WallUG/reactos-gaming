/*
 * Common Item Dialog (IFileOpenDialog / IFileSaveDialog) for ReactOS
 *
 * Implements Vista+ CLSID_FileOpenDialog and CLSID_FileSaveDialog on top of
 * ReactOS's native GetOpenFileNameW, GetSaveFileNameW, and SHBrowseForFolderW.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#include "precomp.h"

#include <wine/list.h>

#ifndef OFN_FORCESHOWHIDDEN
#define OFN_FORCESHOWHIDDEN 0x10000000
#endif

WINE_DEFAULT_DEBUG_CHANNEL(commdlg);

/* Alternate IFileDialogCustomize IID used by some Vista/Win7 apps */
static const GUID IID_IFileDialogCustomizeAlt =
    {0x8016B7B3, 0x3D49, 0x4504, {0xA0, 0xAA, 0x2A, 0x37, 0x49, 0x4E, 0x60, 0x6F}};

typedef HRESULT (WINAPI *PFN_SHCreateItemFromParsingName)(PCWSTR, IBindCtx *, REFIID, void **);
typedef HRESULT (WINAPI *PFN_SHCreateItemFromIDList)(PCIDLIST_ABSOLUTE, REFIID, void **);
typedef HRESULT (WINAPI *PFN_SHCreateShellItemArrayFromIDLists)(UINT, PCIDLIST_ABSOLUTE_ARRAY, IShellItemArray **);
typedef HRESULT (WINAPI *PFN_SHCreateShellItemArrayFromShellItem)(IShellItem *, REFIID, void **);

enum ITEMDLG_TYPE
{
    ITEMDLG_TYPE_OPEN,
    ITEMDLG_TYPE_SAVE
};

typedef struct events_client
{
    struct list entry;
    IFileDialogEvents *pfde;
    DWORD cookie;
} events_client;

typedef struct FileDialogImpl
{
    IFileDialog2 IFileDialog2_iface;
    union
    {
        IFileOpenDialog IFileOpenDialog_iface;
        IFileSaveDialog IFileSaveDialog_iface;
    } u;
    IFileDialogCustomize IFileDialogCustomize_iface;
    LONG ref;
    enum ITEMDLG_TYPE dlg_type;

    FILEOPENDIALOGOPTIONS options;
    COMDLG_FILTERSPEC *filterspecs;
    UINT filterspec_count;
    UINT filetypeindex;

    IShellItem *folder;
    IShellItem *default_folder;
    IShellItem *result;
    IShellItemArray *results;

    LPWSTR filename;
    LPWSTR title;
    LPWSTR ok_label;
    LPWSTR cancel_label;
    LPWSTR filename_label;
    LPWSTR default_ext;
    GUID client_guid;
    BOOL has_client_guid;

    struct list events_clients;
    DWORD next_cookie;
} FileDialogImpl;

static inline FileDialogImpl *impl_from_IFileDialog2(IFileDialog2 *iface)
{
    return CONTAINING_RECORD(iface, FileDialogImpl, IFileDialog2_iface);
}

static inline FileDialogImpl *impl_from_IFileOpenDialog(IFileOpenDialog *iface)
{
    return CONTAINING_RECORD(iface, FileDialogImpl, u.IFileOpenDialog_iface);
}

static inline FileDialogImpl *impl_from_IFileSaveDialog(IFileSaveDialog *iface)
{
    return CONTAINING_RECORD(iface, FileDialogImpl, u.IFileSaveDialog_iface);
}

static inline FileDialogImpl *impl_from_IFileDialogCustomize(IFileDialogCustomize *iface)
{
    return CONTAINING_RECORD(iface, FileDialogImpl, IFileDialogCustomize_iface);
}

static LPWSTR dup_wstr(LPCWSTR src)
{
    size_t len;
    LPWSTR dst;

    if (!src)
        return NULL;

    len = lstrlenW(src) + 1;
    dst = heap_alloc(len * sizeof(WCHAR));
    if (dst)
        memcpy(dst, src, len * sizeof(WCHAR));
    return dst;
}

static void free_filterspecs(FileDialogImpl *This)
{
    UINT i;
    if (!This->filterspecs)
        return;

    for (i = 0; i < This->filterspec_count; i++)
    {
        heap_free((void *)This->filterspecs[i].pszName);
        heap_free((void *)This->filterspecs[i].pszSpec);
    }
    heap_free(This->filterspecs);
    This->filterspecs = NULL;
    This->filterspec_count = 0;
}

static void clear_results(FileDialogImpl *This)
{
    if (This->result)
    {
        IShellItem_Release(This->result);
        This->result = NULL;
    }
    if (This->results)
    {
        IShellItemArray_Release(This->results);
        This->results = NULL;
    }
}

static HRESULT create_shell_item_from_path(LPCWSTR path, IShellItem **ppsi)
{
    HMODULE hShell32;
    PFN_SHCreateItemFromParsingName pSHCreateItemFromParsingName;
    PFN_SHCreateItemFromIDList pSHCreateItemFromIDList;
    LPITEMIDLIST pidl;
    HRESULT hr;

    *ppsi = NULL;
    if (!path || !*path)
        return E_INVALIDARG;

    hShell32 = GetModuleHandleW(L"shell32.dll");
    if (!hShell32)
        hShell32 = LoadLibraryW(L"shell32.dll");
    if (!hShell32)
        return E_FAIL;

    pSHCreateItemFromParsingName = (PFN_SHCreateItemFromParsingName)
        GetProcAddress(hShell32, "SHCreateItemFromParsingName");
    if (pSHCreateItemFromParsingName)
    {
        hr = pSHCreateItemFromParsingName(path, NULL, &IID_IShellItem, (void **)ppsi);
        if (SUCCEEDED(hr))
            return hr;
    }

    /* Fallback for non-existent paths (e.g. Save As new filename) */
    if (!COMDLG32_SHSimpleIDListFromPathAW)
        return E_FAIL;

    pidl = COMDLG32_SHSimpleIDListFromPathAW(path);
    if (!pidl)
        return E_OUTOFMEMORY;

    pSHCreateItemFromIDList = (PFN_SHCreateItemFromIDList)
        GetProcAddress(hShell32, "SHCreateItemFromIDList");
    if (pSHCreateItemFromIDList)
        hr = pSHCreateItemFromIDList(pidl, &IID_IShellItem, (void **)ppsi);
    else
        hr = SHCreateShellItem(NULL, NULL, pidl, ppsi);

    ILFree(pidl);
    return hr;
}

static HRESULT create_shell_item_from_pidl(PCIDLIST_ABSOLUTE pidl, IShellItem **ppsi)
{
    HMODULE hShell32;
    PFN_SHCreateItemFromIDList pSHCreateItemFromIDList;

    *ppsi = NULL;
    if (!pidl)
        return E_INVALIDARG;

    hShell32 = GetModuleHandleW(L"shell32.dll");
    if (hShell32)
    {
        pSHCreateItemFromIDList = (PFN_SHCreateItemFromIDList)
            GetProcAddress(hShell32, "SHCreateItemFromIDList");
        if (pSHCreateItemFromIDList)
            return pSHCreateItemFromIDList(pidl, &IID_IShellItem, (void **)ppsi);
    }

    return SHCreateShellItem(NULL, NULL, pidl, ppsi);
}

static HRESULT create_shell_item_array_from_paths(LPWSTR *paths, UINT count, IShellItemArray **ppsia)
{
    HMODULE hShell32;
    PFN_SHCreateShellItemArrayFromIDLists pSHCreateShellItemArrayFromIDLists;
    PFN_SHCreateShellItemArrayFromShellItem pSHCreateShellItemArrayFromShellItem;
    PCIDLIST_ABSOLUTE *pidls = NULL;
    UINT i;
    HRESULT hr = E_FAIL;

    *ppsia = NULL;
    if (count == 0)
        return E_INVALIDARG;

    hShell32 = GetModuleHandleW(L"shell32.dll");
    if (!hShell32)
        hShell32 = LoadLibraryW(L"shell32.dll");
    if (!hShell32)
        return E_FAIL;

    if (count == 1)
    {
        IShellItem *psi = NULL;
        hr = create_shell_item_from_path(paths[0], &psi);
        if (FAILED(hr))
            return hr;

        pSHCreateShellItemArrayFromShellItem = (PFN_SHCreateShellItemArrayFromShellItem)
            GetProcAddress(hShell32, "SHCreateShellItemArrayFromShellItem");
        if (pSHCreateShellItemArrayFromShellItem)
        {
            hr = pSHCreateShellItemArrayFromShellItem(psi, &IID_IShellItemArray, (void **)ppsia);
            IShellItem_Release(psi);
            if (SUCCEEDED(hr))
                return hr;
        }
        else
        {
            IShellItem_Release(psi);
        }
    }

    pSHCreateShellItemArrayFromIDLists = (PFN_SHCreateShellItemArrayFromIDLists)
        GetProcAddress(hShell32, "SHCreateShellItemArrayFromIDLists");
    if (!pSHCreateShellItemArrayFromIDLists)
        return E_NOTIMPL;

    pidls = heap_alloc_zero(count * sizeof(PCIDLIST_ABSOLUTE));
    if (!pidls)
        return E_OUTOFMEMORY;

    for (i = 0; i < count; i++)
    {
        LPITEMIDLIST pidl = NULL;
        hr = SHParseDisplayName(paths[i], NULL, &pidl, 0, NULL);
        if (FAILED(hr) && COMDLG32_SHSimpleIDListFromPathAW)
            pidl = COMDLG32_SHSimpleIDListFromPathAW(paths[i]);
        if (!pidl)
        {
            hr = E_FAIL;
            break;
        }
        pidls[i] = pidl;
    }

    if (i == count)
        hr = pSHCreateShellItemArrayFromIDLists(count, pidls, ppsia);

    for (i = 0; i < count; i++)
    {
        if (pidls[i])
            ILFree((LPITEMIDLIST)pidls[i]);
    }
    heap_free(pidls);
    return hr;
}

static LPWSTR build_ofn_filter(const COMDLG_FILTERSPEC *specs, UINT count)
{
    size_t total = 1;
    UINT i;
    LPWSTR buf, p;

    if (!specs || count == 0)
        return NULL;

    for (i = 0; i < count; i++)
    {
        LPCWSTR name = specs[i].pszName ? specs[i].pszName : L"";
        LPCWSTR spec = specs[i].pszSpec ? specs[i].pszSpec : L"*.*";
        total += lstrlenW(name) + 1 + lstrlenW(spec) + 1;
    }

    buf = heap_alloc(total * sizeof(WCHAR));
    if (!buf)
        return NULL;

    p = buf;
    for (i = 0; i < count; i++)
    {
        LPCWSTR name = specs[i].pszName ? specs[i].pszName : L"";
        LPCWSTR spec = specs[i].pszSpec ? specs[i].pszSpec : L"*.*";
        size_t len;

        len = lstrlenW(name) + 1;
        memcpy(p, name, len * sizeof(WCHAR));
        p += len;

        len = lstrlenW(spec) + 1;
        memcpy(p, spec, len * sizeof(WCHAR));
        p += len;
    }
    *p = 0;
    return buf;
}

static LPWSTR get_initial_dir(FileDialogImpl *This)
{
    IShellItem *psi = This->folder ? This->folder : This->default_folder;
    LPWSTR path = NULL;
    LPWSTR ret = NULL;

    if (psi && SUCCEEDED(IShellItem_GetDisplayName(psi, SIGDN_FILESYSPATH, &path)) && path)
    {
        ret = dup_wstr(path);
        CoTaskMemFree(path);
    }
    return ret;
}

static void update_folder_from_path(FileDialogImpl *This, LPCWSTR path, BOOL is_dir)
{
    WCHAR dir[MAX_PATH];
    IShellItem *psi = NULL;

    if (!path || !*path)
        return;

    lstrcpynW(dir, path, MAX_PATH);
    if (!is_dir)
        PathRemoveFileSpecW(dir);

    if (dir[0] && SUCCEEDED(create_shell_item_from_path(dir, &psi)))
    {
        if (This->folder)
            IShellItem_Release(This->folder);
        This->folder = psi;
    }
}

static int CALLBACK browse_folder_callback(HWND hwnd, UINT uMsg, LPARAM lParam, LPARAM lpData)
{
    if (uMsg == BFFM_INITIALIZED && lpData)
        SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, lpData);
    return 0;
}

static HRESULT show_folder_picker(FileDialogImpl *This, HWND hwndOwner)
{
    BROWSEINFOW bi;
    WCHAR display_name[MAX_PATH];
    WCHAR chosen_path[MAX_PATH];
    LPWSTR init_dir;
    LPITEMIDLIST pidl;
    IShellItem *psi = NULL;
    IShellItemArray *psia = NULL;
    HRESULT hr;

    ZeroMemory(&bi, sizeof(bi));
    display_name[0] = 0;
    chosen_path[0] = 0;

    init_dir = get_initial_dir(This);

    bi.hwndOwner = hwndOwner;
    bi.pszDisplayName = display_name;
    bi.lpszTitle = This->title ? This->title : L"Select Folder";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = browse_folder_callback;
    bi.lParam = (LPARAM)init_dir;

    pidl = SHBrowseForFolderW(&bi);
    heap_free(init_dir);

    if (!pidl)
        return HRESULT_FROM_WIN32(ERROR_CANCELLED);

    if (!SHGetPathFromIDListW(pidl, chosen_path))
    {
        ILFree(pidl);
        return E_FAIL;
    }

    hr = create_shell_item_from_pidl(pidl, &psi);
    ILFree(pidl);
    if (FAILED(hr))
        hr = create_shell_item_from_path(chosen_path, &psi);
    if (FAILED(hr))
        return hr;

    clear_results(This);
    This->result = psi;

    {
        LPWSTR arr[1];
        arr[0] = chosen_path;
        if (SUCCEEDED(create_shell_item_array_from_paths(arr, 1, &psia)))
            This->results = psia;
    }

    update_folder_from_path(This, chosen_path, TRUE);
    return S_OK;
}

static HRESULT show_file_dialog(FileDialogImpl *This, HWND hwndOwner)
{
    OPENFILENAMEW ofn;
    LPWSTR file_buf;
    DWORD buf_chars;
    LPWSTR filter_buf;
    LPWSTR init_dir;
    DWORD flags;
    BOOL ok;
    HRESULT hr = S_OK;
    events_client *client;

    if (This->options & FOS_PICKFOLDERS)
        return show_folder_picker(This, hwndOwner);

    buf_chars = (This->options & FOS_ALLOWMULTISELECT) ? 65536 : 4096;
    file_buf = heap_alloc_zero(buf_chars * sizeof(WCHAR));
    if (!file_buf)
        return E_OUTOFMEMORY;

    if (This->filename && This->filename[0])
        lstrcpynW(file_buf, This->filename, buf_chars);

    filter_buf = build_ofn_filter(This->filterspecs, This->filterspec_count);
    init_dir = get_initial_dir(This);

    flags = OFN_EXPLORER | OFN_HIDEREADONLY;
    if (This->options & FOS_OVERWRITEPROMPT)    flags |= OFN_OVERWRITEPROMPT;
    if (This->options & FOS_NOCHANGEDIR)        flags |= OFN_NOCHANGEDIR;
    if (This->options & FOS_ALLOWMULTISELECT)   flags |= OFN_ALLOWMULTISELECT;
    if (This->options & FOS_PATHMUSTEXIST)      flags |= OFN_PATHMUSTEXIST;
    if (This->options & FOS_FILEMUSTEXIST)      flags |= OFN_FILEMUSTEXIST;
    if (This->options & FOS_CREATEPROMPT)       flags |= OFN_CREATEPROMPT;
    if (This->options & FOS_NOREADONLYRETURN)   flags |= OFN_NOREADONLYRETURN;
    if (This->options & FOS_NODEREFERENCELINKS) flags |= OFN_NODEREFERENCELINKS;
    if (This->options & FOS_NOVALIDATE)         flags |= OFN_NOVALIDATE;
    if (This->options & FOS_DONTADDTORECENT)    flags |= OFN_DONTADDTORECENT;
    if (This->options & FOS_FORCESHOWHIDDEN)    flags |= OFN_FORCESHOWHIDDEN;

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwndOwner;
    ofn.lpstrFilter = filter_buf;
    ofn.nFilterIndex = This->filetypeindex ? This->filetypeindex : 1;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = buf_chars;
    ofn.lpstrInitialDir = init_dir;
    ofn.lpstrTitle = This->title;
    ofn.Flags = flags;
    ofn.lpstrDefExt = This->default_ext;

    if (This->dlg_type == ITEMDLG_TYPE_SAVE)
        ok = GetSaveFileNameW(&ofn);
    else
        ok = GetOpenFileNameW(&ofn);

    heap_free(filter_buf);
    heap_free(init_dir);

    if (!ok)
    {
        DWORD cderr = CommDlgExtendedError();
        heap_free(file_buf);
        if (cderr == 0)
            return HRESULT_FROM_WIN32(ERROR_CANCELLED);
        WARN("GetOpen/SaveFileNameW failed, CommDlgExtendedError=0x%08x\n", cderr);
        return E_FAIL;
    }

    This->filetypeindex = ofn.nFilterIndex;
    clear_results(This);

    if ((This->options & FOS_ALLOWMULTISELECT) && This->dlg_type == ITEMDLG_TYPE_OPEN)
    {
        LPCWSTR p = file_buf;
        size_t first_len = lstrlenW(p);
        LPCWSTR next = p + first_len + 1;

        if (*next == 0)
        {
            /* Single file selected */
            LPWSTR arr[1];
            arr[0] = file_buf;
            hr = create_shell_item_from_path(file_buf, &This->result);
            if (SUCCEEDED(hr))
            {
                create_shell_item_array_from_paths(arr, 1, &This->results);
                update_folder_from_path(This, file_buf, FALSE);
            }
        }
        else
        {
            /* Multiple files selected: dir\0file1\0file2\0\0 */
            UINT count = 0, idx = 0;
            LPCWSTR scan = next;
            LPWSTR *paths;
            BOOL has_slash = (first_len > 0 && p[first_len - 1] == L'\\');

            while (*scan)
            {
                count++;
                scan += lstrlenW(scan) + 1;
            }

            paths = heap_alloc_zero(count * sizeof(LPWSTR));
            if (!paths)
            {
                heap_free(file_buf);
                return E_OUTOFMEMORY;
            }

            scan = next;
            while (*scan && idx < count)
            {
                size_t flen = lstrlenW(scan);
                size_t plen = first_len + (has_slash ? 0 : 1) + flen + 1;
                paths[idx] = heap_alloc(plen * sizeof(WCHAR));
                if (paths[idx])
                {
                    lstrcpyW(paths[idx], p);
                    if (!has_slash)
                        lstrcatW(paths[idx], L"\\");
                    lstrcatW(paths[idx], scan);
                }
                idx++;
                scan += flen + 1;
            }

            hr = create_shell_item_from_path(paths[0], &This->result);
            if (SUCCEEDED(hr))
                hr = create_shell_item_array_from_paths(paths, count, &This->results);
            update_folder_from_path(This, p, TRUE);

            for (idx = 0; idx < count; idx++)
                heap_free(paths[idx]);
            heap_free(paths);
        }
    }
    else
    {
        LPWSTR arr[1];
        arr[0] = file_buf;
        hr = create_shell_item_from_path(file_buf, &This->result);
        if (SUCCEEDED(hr))
        {
            if (This->dlg_type == ITEMDLG_TYPE_OPEN)
                create_shell_item_array_from_paths(arr, 1, &This->results);
            update_folder_from_path(This, file_buf, FALSE);
        }
    }

    heap_free(file_buf);

    if (SUCCEEDED(hr))
    {
        LIST_FOR_EACH_ENTRY(client, &This->events_clients, events_client, entry)
        {
            IFileDialogEvents_OnFileOk(client->pfde, (IFileDialog *)&This->IFileDialog2_iface);
        }
    }

    return hr;
}

/**************************************************************************
 * IFileDialog2 / IFileDialog / IModalWindow implementation
 */
static HRESULT WINAPI IFileDialog2_fnQueryInterface(IFileDialog2 *iface, REFIID riid, void **ppv)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);

    TRACE("%p (%s, %p)\n", This, debugstr_guid(riid), ppv);

    if (!ppv)
        return E_POINTER;
    *ppv = NULL;

    if (IsEqualGUID(riid, &IID_IUnknown) ||
        IsEqualGUID(riid, &IID_IModalWindow) ||
        IsEqualGUID(riid, &IID_IFileDialog) ||
        IsEqualGUID(riid, &IID_IFileDialog2))
    {
        *ppv = &This->IFileDialog2_iface;
    }
    else if (This->dlg_type == ITEMDLG_TYPE_OPEN && IsEqualGUID(riid, &IID_IFileOpenDialog))
    {
        *ppv = &This->u.IFileOpenDialog_iface;
    }
    else if (This->dlg_type == ITEMDLG_TYPE_SAVE && IsEqualGUID(riid, &IID_IFileSaveDialog))
    {
        *ppv = &This->u.IFileSaveDialog_iface;
    }
    else if (IsEqualGUID(riid, &IID_IFileDialogCustomize) ||
             IsEqualGUID(riid, &IID_IFileDialogCustomizeAlt))
    {
        *ppv = &This->IFileDialogCustomize_iface;
    }

    if (*ppv)
    {
        IUnknown_AddRef((IUnknown *)*ppv);
        return S_OK;
    }

    WARN("Unsupported interface %s\n", debugstr_guid(riid));
    return E_NOINTERFACE;
}

static ULONG WINAPI IFileDialog2_fnAddRef(IFileDialog2 *iface)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    return InterlockedIncrement(&This->ref);
}

static ULONG WINAPI IFileDialog2_fnRelease(IFileDialog2 *iface)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    ULONG ref = InterlockedDecrement(&This->ref);

    if (!ref)
    {
        events_client *client, *next;
        LIST_FOR_EACH_ENTRY_SAFE(client, next, &This->events_clients, events_client, entry)
        {
            list_remove(&client->entry);
            IFileDialogEvents_Release(client->pfde);
            heap_free(client);
        }

        clear_results(This);
        if (This->folder)
            IShellItem_Release(This->folder);
        if (This->default_folder)
            IShellItem_Release(This->default_folder);
        free_filterspecs(This);
        heap_free(This->filename);
        heap_free(This->title);
        heap_free(This->ok_label);
        heap_free(This->cancel_label);
        heap_free(This->filename_label);
        heap_free(This->default_ext);
        heap_free(This);
    }
    return ref;
}

static HRESULT WINAPI IFileDialog2_fnShow(IFileDialog2 *iface, HWND hwndOwner)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    TRACE("%p (%p)\n", This, hwndOwner);
    return show_file_dialog(This, hwndOwner);
}

static HRESULT WINAPI IFileDialog2_fnSetFileTypes(IFileDialog2 *iface, UINT cFileTypes,
                                                  const COMDLG_FILTERSPEC *rgFilterSpec)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    UINT i;

    TRACE("%p (%u, %p)\n", This, cFileTypes, rgFilterSpec);

    if (cFileTypes && !rgFilterSpec)
        return E_INVALIDARG;

    free_filterspecs(This);
    if (cFileTypes == 0)
        return S_OK;

    This->filterspecs = heap_alloc_zero(cFileTypes * sizeof(COMDLG_FILTERSPEC));
    if (!This->filterspecs)
        return E_OUTOFMEMORY;

    for (i = 0; i < cFileTypes; i++)
    {
        This->filterspecs[i].pszName = dup_wstr(rgFilterSpec[i].pszName);
        This->filterspecs[i].pszSpec = dup_wstr(rgFilterSpec[i].pszSpec);
    }
    This->filterspec_count = cFileTypes;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetFileTypeIndex(IFileDialog2 *iface, UINT iFileType)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    This->filetypeindex = iFileType;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnGetFileTypeIndex(IFileDialog2 *iface, UINT *piFileType)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (!piFileType)
        return E_INVALIDARG;
    *piFileType = This->filetypeindex;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnAdvise(IFileDialog2 *iface, IFileDialogEvents *pfde,
                                            DWORD *pdwCookie)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    events_client *client;

    if (!pfde || !pdwCookie)
        return E_INVALIDARG;

    client = heap_alloc(sizeof(*client));
    if (!client)
        return E_OUTOFMEMORY;

    IFileDialogEvents_AddRef(pfde);
    client->pfde = pfde;
    client->cookie = ++This->next_cookie;
    list_add_tail(&This->events_clients, &client->entry);
    *pdwCookie = client->cookie;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnUnadvise(IFileDialog2 *iface, DWORD dwCookie)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    events_client *client, *next;

    LIST_FOR_EACH_ENTRY_SAFE(client, next, &This->events_clients, events_client, entry)
    {
        if (client->cookie == dwCookie)
        {
            list_remove(&client->entry);
            IFileDialogEvents_Release(client->pfde);
            heap_free(client);
            return S_OK;
        }
    }
    return E_INVALIDARG;
}

static HRESULT WINAPI IFileDialog2_fnSetOptions(IFileDialog2 *iface, FILEOPENDIALOGOPTIONS fos)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    This->options = fos;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnGetOptions(IFileDialog2 *iface, FILEOPENDIALOGOPTIONS *pfos)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (!pfos)
        return E_INVALIDARG;
    *pfos = This->options;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetDefaultFolder(IFileDialog2 *iface, IShellItem *psi)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (This->default_folder)
        IShellItem_Release(This->default_folder);
    This->default_folder = psi;
    if (psi)
        IShellItem_AddRef(psi);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetFolder(IFileDialog2 *iface, IShellItem *psi)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (This->folder)
        IShellItem_Release(This->folder);
    This->folder = psi;
    if (psi)
        IShellItem_AddRef(psi);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnGetFolder(IFileDialog2 *iface, IShellItem **ppsi)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    IShellItem *psi;

    if (!ppsi)
        return E_INVALIDARG;
    *ppsi = NULL;

    psi = This->folder ? This->folder : This->default_folder;
    if (!psi)
        return E_FAIL;

    IShellItem_AddRef(psi);
    *ppsi = psi;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnGetCurrentSelection(IFileDialog2 *iface, IShellItem **ppsi)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (!ppsi)
        return E_INVALIDARG;
    *ppsi = NULL;
    if (!This->result)
        return E_FAIL;
    IShellItem_AddRef(This->result);
    *ppsi = This->result;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetFileName(IFileDialog2 *iface, LPCWSTR pszName)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    heap_free(This->filename);
    This->filename = dup_wstr(pszName);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnGetFileName(IFileDialog2 *iface, LPWSTR *pszName)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    LPCWSTR src;
    size_t len;

    if (!pszName)
        return E_INVALIDARG;
    *pszName = NULL;

    src = This->filename ? This->filename : L"";
    len = lstrlenW(src) + 1;
    *pszName = CoTaskMemAlloc(len * sizeof(WCHAR));
    if (!*pszName)
        return E_OUTOFMEMORY;
    memcpy(*pszName, src, len * sizeof(WCHAR));
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetTitle(IFileDialog2 *iface, LPCWSTR pszTitle)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    heap_free(This->title);
    This->title = dup_wstr(pszTitle);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetOkButtonLabel(IFileDialog2 *iface, LPCWSTR pszText)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    heap_free(This->ok_label);
    This->ok_label = dup_wstr(pszText);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetFileNameLabel(IFileDialog2 *iface, LPCWSTR pszLabel)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    heap_free(This->filename_label);
    This->filename_label = dup_wstr(pszLabel);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnGetResult(IFileDialog2 *iface, IShellItem **ppsi)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (!ppsi)
        return E_INVALIDARG;
    *ppsi = NULL;
    if (!This->result)
        return E_UNEXPECTED;
    IShellItem_AddRef(This->result);
    *ppsi = This->result;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnAddPlace(IFileDialog2 *iface, IShellItem *psi, FDAP fdap)
{
    TRACE("%p (%p, %d)\n", iface, psi, fdap);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetDefaultExtension(IFileDialog2 *iface, LPCWSTR pszDefaultExtension)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    heap_free(This->default_ext);
    This->default_ext = dup_wstr(pszDefaultExtension);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnClose(IFileDialog2 *iface, HRESULT hr)
{
    TRACE("%p (0x%08x)\n", iface, hr);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetClientGuid(IFileDialog2 *iface, REFGUID guid)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    if (!guid)
        return E_INVALIDARG;
    This->client_guid = *guid;
    This->has_client_guid = TRUE;
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnClearClientData(IFileDialog2 *iface)
{
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetFilter(IFileDialog2 *iface, IShellItemFilter *pFilter)
{
    TRACE("%p (%p)\n", iface, pFilter);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetCancelButtonLabel(IFileDialog2 *iface, LPCWSTR pszLabel)
{
    FileDialogImpl *This = impl_from_IFileDialog2(iface);
    heap_free(This->cancel_label);
    This->cancel_label = dup_wstr(pszLabel);
    return S_OK;
}

static HRESULT WINAPI IFileDialog2_fnSetNavigationRoot(IFileDialog2 *iface, IShellItem *psi)
{
    TRACE("%p (%p)\n", iface, psi);
    return S_OK;
}

static const IFileDialog2Vtbl vt_IFileDialog2 =
{
    IFileDialog2_fnQueryInterface,
    IFileDialog2_fnAddRef,
    IFileDialog2_fnRelease,
    IFileDialog2_fnShow,
    IFileDialog2_fnSetFileTypes,
    IFileDialog2_fnSetFileTypeIndex,
    IFileDialog2_fnGetFileTypeIndex,
    IFileDialog2_fnAdvise,
    IFileDialog2_fnUnadvise,
    IFileDialog2_fnSetOptions,
    IFileDialog2_fnGetOptions,
    IFileDialog2_fnSetDefaultFolder,
    IFileDialog2_fnSetFolder,
    IFileDialog2_fnGetFolder,
    IFileDialog2_fnGetCurrentSelection,
    IFileDialog2_fnSetFileName,
    IFileDialog2_fnGetFileName,
    IFileDialog2_fnSetTitle,
    IFileDialog2_fnSetOkButtonLabel,
    IFileDialog2_fnSetFileNameLabel,
    IFileDialog2_fnGetResult,
    IFileDialog2_fnAddPlace,
    IFileDialog2_fnSetDefaultExtension,
    IFileDialog2_fnClose,
    IFileDialog2_fnSetClientGuid,
    IFileDialog2_fnClearClientData,
    IFileDialog2_fnSetFilter,
    IFileDialog2_fnSetCancelButtonLabel,
    IFileDialog2_fnSetNavigationRoot
};

/**************************************************************************
 * IFileOpenDialog forwarding implementation
 */
static HRESULT WINAPI IFileOpenDialog_fnQueryInterface(IFileOpenDialog *iface, REFIID riid, void **ppv)
{
    return IFileDialog2_fnQueryInterface(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, riid, ppv);
}

static ULONG WINAPI IFileOpenDialog_fnAddRef(IFileOpenDialog *iface)
{
    return IFileDialog2_fnAddRef(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface);
}

static ULONG WINAPI IFileOpenDialog_fnRelease(IFileOpenDialog *iface)
{
    return IFileDialog2_fnRelease(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface);
}

static HRESULT WINAPI IFileOpenDialog_fnShow(IFileOpenDialog *iface, HWND hwndOwner)
{
    return IFileDialog2_fnShow(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, hwndOwner);
}

static HRESULT WINAPI IFileOpenDialog_fnSetFileTypes(IFileOpenDialog *iface, UINT cFileTypes, const COMDLG_FILTERSPEC *rgFilterSpec)
{
    return IFileDialog2_fnSetFileTypes(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, cFileTypes, rgFilterSpec);
}

static HRESULT WINAPI IFileOpenDialog_fnSetFileTypeIndex(IFileOpenDialog *iface, UINT iFileType)
{
    return IFileDialog2_fnSetFileTypeIndex(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, iFileType);
}

static HRESULT WINAPI IFileOpenDialog_fnGetFileTypeIndex(IFileOpenDialog *iface, UINT *piFileType)
{
    return IFileDialog2_fnGetFileTypeIndex(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, piFileType);
}

static HRESULT WINAPI IFileOpenDialog_fnAdvise(IFileOpenDialog *iface, IFileDialogEvents *pfde, DWORD *pdwCookie)
{
    return IFileDialog2_fnAdvise(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pfde, pdwCookie);
}

static HRESULT WINAPI IFileOpenDialog_fnUnadvise(IFileOpenDialog *iface, DWORD dwCookie)
{
    return IFileDialog2_fnUnadvise(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, dwCookie);
}

static HRESULT WINAPI IFileOpenDialog_fnSetOptions(IFileOpenDialog *iface, FILEOPENDIALOGOPTIONS fos)
{
    return IFileDialog2_fnSetOptions(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, fos);
}

static HRESULT WINAPI IFileOpenDialog_fnGetOptions(IFileOpenDialog *iface, FILEOPENDIALOGOPTIONS *pfos)
{
    return IFileDialog2_fnGetOptions(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pfos);
}

static HRESULT WINAPI IFileOpenDialog_fnSetDefaultFolder(IFileOpenDialog *iface, IShellItem *psi)
{
    return IFileDialog2_fnSetDefaultFolder(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, psi);
}

static HRESULT WINAPI IFileOpenDialog_fnSetFolder(IFileOpenDialog *iface, IShellItem *psi)
{
    return IFileDialog2_fnSetFolder(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, psi);
}

static HRESULT WINAPI IFileOpenDialog_fnGetFolder(IFileOpenDialog *iface, IShellItem **ppsi)
{
    return IFileDialog2_fnGetFolder(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, ppsi);
}

static HRESULT WINAPI IFileOpenDialog_fnGetCurrentSelection(IFileOpenDialog *iface, IShellItem **ppsi)
{
    return IFileDialog2_fnGetCurrentSelection(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, ppsi);
}

static HRESULT WINAPI IFileOpenDialog_fnSetFileName(IFileOpenDialog *iface, LPCWSTR pszName)
{
    return IFileDialog2_fnSetFileName(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pszName);
}

static HRESULT WINAPI IFileOpenDialog_fnGetFileName(IFileOpenDialog *iface, LPWSTR *pszName)
{
    return IFileDialog2_fnGetFileName(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pszName);
}

static HRESULT WINAPI IFileOpenDialog_fnSetTitle(IFileOpenDialog *iface, LPCWSTR pszTitle)
{
    return IFileDialog2_fnSetTitle(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pszTitle);
}

static HRESULT WINAPI IFileOpenDialog_fnSetOkButtonLabel(IFileOpenDialog *iface, LPCWSTR pszText)
{
    return IFileDialog2_fnSetOkButtonLabel(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pszText);
}

static HRESULT WINAPI IFileOpenDialog_fnSetFileNameLabel(IFileOpenDialog *iface, LPCWSTR pszLabel)
{
    return IFileDialog2_fnSetFileNameLabel(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pszLabel);
}

static HRESULT WINAPI IFileOpenDialog_fnGetResult(IFileOpenDialog *iface, IShellItem **ppsi)
{
    return IFileDialog2_fnGetResult(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, ppsi);
}

static HRESULT WINAPI IFileOpenDialog_fnAddPlace(IFileOpenDialog *iface, IShellItem *psi, FDAP fdap)
{
    return IFileDialog2_fnAddPlace(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, psi, fdap);
}

static HRESULT WINAPI IFileOpenDialog_fnSetDefaultExtension(IFileOpenDialog *iface, LPCWSTR pszDefaultExtension)
{
    return IFileDialog2_fnSetDefaultExtension(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pszDefaultExtension);
}

static HRESULT WINAPI IFileOpenDialog_fnClose(IFileOpenDialog *iface, HRESULT hr)
{
    return IFileDialog2_fnClose(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, hr);
}

static HRESULT WINAPI IFileOpenDialog_fnSetClientGuid(IFileOpenDialog *iface, REFGUID guid)
{
    return IFileDialog2_fnSetClientGuid(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, guid);
}

static HRESULT WINAPI IFileOpenDialog_fnClearClientData(IFileOpenDialog *iface)
{
    return IFileDialog2_fnClearClientData(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface);
}

static HRESULT WINAPI IFileOpenDialog_fnSetFilter(IFileOpenDialog *iface, IShellItemFilter *pFilter)
{
    return IFileDialog2_fnSetFilter(&impl_from_IFileOpenDialog(iface)->IFileDialog2_iface, pFilter);
}

static HRESULT WINAPI IFileOpenDialog_fnGetResults(IFileOpenDialog *iface, IShellItemArray **ppenum)
{
    FileDialogImpl *This = impl_from_IFileOpenDialog(iface);
    if (!ppenum)
        return E_INVALIDARG;
    *ppenum = NULL;
    if (!This->results)
        return E_UNEXPECTED;
    IShellItemArray_AddRef(This->results);
    *ppenum = This->results;
    return S_OK;
}

static HRESULT WINAPI IFileOpenDialog_fnGetSelectedItems(IFileOpenDialog *iface, IShellItemArray **ppsai)
{
    return IFileOpenDialog_fnGetResults(iface, ppsai);
}

static const IFileOpenDialogVtbl vt_IFileOpenDialog =
{
    IFileOpenDialog_fnQueryInterface,
    IFileOpenDialog_fnAddRef,
    IFileOpenDialog_fnRelease,
    IFileOpenDialog_fnShow,
    IFileOpenDialog_fnSetFileTypes,
    IFileOpenDialog_fnSetFileTypeIndex,
    IFileOpenDialog_fnGetFileTypeIndex,
    IFileOpenDialog_fnAdvise,
    IFileOpenDialog_fnUnadvise,
    IFileOpenDialog_fnSetOptions,
    IFileOpenDialog_fnGetOptions,
    IFileOpenDialog_fnSetDefaultFolder,
    IFileOpenDialog_fnSetFolder,
    IFileOpenDialog_fnGetFolder,
    IFileOpenDialog_fnGetCurrentSelection,
    IFileOpenDialog_fnSetFileName,
    IFileOpenDialog_fnGetFileName,
    IFileOpenDialog_fnSetTitle,
    IFileOpenDialog_fnSetOkButtonLabel,
    IFileOpenDialog_fnSetFileNameLabel,
    IFileOpenDialog_fnGetResult,
    IFileOpenDialog_fnAddPlace,
    IFileOpenDialog_fnSetDefaultExtension,
    IFileOpenDialog_fnClose,
    IFileOpenDialog_fnSetClientGuid,
    IFileOpenDialog_fnClearClientData,
    IFileOpenDialog_fnSetFilter,
    IFileOpenDialog_fnGetResults,
    IFileOpenDialog_fnGetSelectedItems
};

/**************************************************************************
 * IFileSaveDialog forwarding implementation
 */
static HRESULT WINAPI IFileSaveDialog_fnQueryInterface(IFileSaveDialog *iface, REFIID riid, void **ppv)
{
    return IFileDialog2_fnQueryInterface(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, riid, ppv);
}

static ULONG WINAPI IFileSaveDialog_fnAddRef(IFileSaveDialog *iface)
{
    return IFileDialog2_fnAddRef(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface);
}

static ULONG WINAPI IFileSaveDialog_fnRelease(IFileSaveDialog *iface)
{
    return IFileDialog2_fnRelease(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface);
}

static HRESULT WINAPI IFileSaveDialog_fnShow(IFileSaveDialog *iface, HWND hwndOwner)
{
    return IFileDialog2_fnShow(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, hwndOwner);
}

static HRESULT WINAPI IFileSaveDialog_fnSetFileTypes(IFileSaveDialog *iface, UINT cFileTypes, const COMDLG_FILTERSPEC *rgFilterSpec)
{
    return IFileDialog2_fnSetFileTypes(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, cFileTypes, rgFilterSpec);
}

static HRESULT WINAPI IFileSaveDialog_fnSetFileTypeIndex(IFileSaveDialog *iface, UINT iFileType)
{
    return IFileDialog2_fnSetFileTypeIndex(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, iFileType);
}

static HRESULT WINAPI IFileSaveDialog_fnGetFileTypeIndex(IFileSaveDialog *iface, UINT *piFileType)
{
    return IFileDialog2_fnGetFileTypeIndex(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, piFileType);
}

static HRESULT WINAPI IFileSaveDialog_fnAdvise(IFileSaveDialog *iface, IFileDialogEvents *pfde, DWORD *pdwCookie)
{
    return IFileDialog2_fnAdvise(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pfde, pdwCookie);
}

static HRESULT WINAPI IFileSaveDialog_fnUnadvise(IFileSaveDialog *iface, DWORD dwCookie)
{
    return IFileDialog2_fnUnadvise(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, dwCookie);
}

static HRESULT WINAPI IFileSaveDialog_fnSetOptions(IFileSaveDialog *iface, FILEOPENDIALOGOPTIONS fos)
{
    return IFileDialog2_fnSetOptions(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, fos);
}

static HRESULT WINAPI IFileSaveDialog_fnGetOptions(IFileSaveDialog *iface, FILEOPENDIALOGOPTIONS *pfos)
{
    return IFileDialog2_fnGetOptions(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pfos);
}

static HRESULT WINAPI IFileSaveDialog_fnSetDefaultFolder(IFileSaveDialog *iface, IShellItem *psi)
{
    return IFileDialog2_fnSetDefaultFolder(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, psi);
}

static HRESULT WINAPI IFileSaveDialog_fnSetFolder(IFileSaveDialog *iface, IShellItem *psi)
{
    return IFileDialog2_fnSetFolder(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, psi);
}

static HRESULT WINAPI IFileSaveDialog_fnGetFolder(IFileSaveDialog *iface, IShellItem **ppsi)
{
    return IFileDialog2_fnGetFolder(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, ppsi);
}

static HRESULT WINAPI IFileSaveDialog_fnGetCurrentSelection(IFileSaveDialog *iface, IShellItem **ppsi)
{
    return IFileDialog2_fnGetCurrentSelection(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, ppsi);
}

static HRESULT WINAPI IFileSaveDialog_fnSetFileName(IFileSaveDialog *iface, LPCWSTR pszName)
{
    return IFileDialog2_fnSetFileName(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pszName);
}

static HRESULT WINAPI IFileSaveDialog_fnGetFileName(IFileSaveDialog *iface, LPWSTR *pszName)
{
    return IFileDialog2_fnGetFileName(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pszName);
}

static HRESULT WINAPI IFileSaveDialog_fnSetTitle(IFileSaveDialog *iface, LPCWSTR pszTitle)
{
    return IFileDialog2_fnSetTitle(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pszTitle);
}

static HRESULT WINAPI IFileSaveDialog_fnSetOkButtonLabel(IFileSaveDialog *iface, LPCWSTR pszText)
{
    return IFileDialog2_fnSetOkButtonLabel(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pszText);
}

static HRESULT WINAPI IFileSaveDialog_fnSetFileNameLabel(IFileSaveDialog *iface, LPCWSTR pszLabel)
{
    return IFileDialog2_fnSetFileNameLabel(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pszLabel);
}

static HRESULT WINAPI IFileSaveDialog_fnGetResult(IFileSaveDialog *iface, IShellItem **ppsi)
{
    return IFileDialog2_fnGetResult(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, ppsi);
}

static HRESULT WINAPI IFileSaveDialog_fnAddPlace(IFileSaveDialog *iface, IShellItem *psi, FDAP fdap)
{
    return IFileDialog2_fnAddPlace(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, psi, fdap);
}

static HRESULT WINAPI IFileSaveDialog_fnSetDefaultExtension(IFileSaveDialog *iface, LPCWSTR pszDefaultExtension)
{
    return IFileDialog2_fnSetDefaultExtension(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pszDefaultExtension);
}

static HRESULT WINAPI IFileSaveDialog_fnClose(IFileSaveDialog *iface, HRESULT hr)
{
    return IFileDialog2_fnClose(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, hr);
}

static HRESULT WINAPI IFileSaveDialog_fnSetClientGuid(IFileSaveDialog *iface, REFGUID guid)
{
    return IFileDialog2_fnSetClientGuid(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, guid);
}

static HRESULT WINAPI IFileSaveDialog_fnClearClientData(IFileSaveDialog *iface)
{
    return IFileDialog2_fnClearClientData(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface);
}

static HRESULT WINAPI IFileSaveDialog_fnSetFilter(IFileSaveDialog *iface, IShellItemFilter *pFilter)
{
    return IFileDialog2_fnSetFilter(&impl_from_IFileSaveDialog(iface)->IFileDialog2_iface, pFilter);
}

static HRESULT WINAPI IFileSaveDialog_fnSetSaveAsItem(IFileSaveDialog *iface, IShellItem *psi)
{
    FileDialogImpl *This = impl_from_IFileSaveDialog(iface);
    LPWSTR path = NULL;
    IShellItem *parent = NULL;

    if (!psi)
        return E_INVALIDARG;

    if (SUCCEEDED(IShellItem_GetDisplayName(psi, SIGDN_NORMALDISPLAY, &path)) && path)
    {
        IFileDialog2_fnSetFileName(&This->IFileDialog2_iface, path);
        CoTaskMemFree(path);
    }
    if (SUCCEEDED(IShellItem_GetParent(psi, &parent)) && parent)
    {
        IFileDialog2_fnSetFolder(&This->IFileDialog2_iface, parent);
        IShellItem_Release(parent);
    }
    return S_OK;
}

static HRESULT WINAPI IFileSaveDialog_fnSetProperties(IFileSaveDialog *iface, IPropertyStore *pStore)
{
    return S_OK;
}

static HRESULT WINAPI IFileSaveDialog_fnSetCollectedProperties(IFileSaveDialog *iface, IPropertyDescriptionList *pList, BOOL fAppendDefault)
{
    return S_OK;
}

static HRESULT WINAPI IFileSaveDialog_fnGetProperties(IFileSaveDialog *iface, IPropertyStore **ppStore)
{
    if (ppStore)
        *ppStore = NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI IFileSaveDialog_fnApplyProperties(IFileSaveDialog *iface, IShellItem *psi, IPropertyStore *pStore, HWND hwnd, IFileOperationProgressSink *pSink)
{
    return S_OK;
}

static const IFileSaveDialogVtbl vt_IFileSaveDialog =
{
    IFileSaveDialog_fnQueryInterface,
    IFileSaveDialog_fnAddRef,
    IFileSaveDialog_fnRelease,
    IFileSaveDialog_fnShow,
    IFileSaveDialog_fnSetFileTypes,
    IFileSaveDialog_fnSetFileTypeIndex,
    IFileSaveDialog_fnGetFileTypeIndex,
    IFileSaveDialog_fnAdvise,
    IFileSaveDialog_fnUnadvise,
    IFileSaveDialog_fnSetOptions,
    IFileSaveDialog_fnGetOptions,
    IFileSaveDialog_fnSetDefaultFolder,
    IFileSaveDialog_fnSetFolder,
    IFileSaveDialog_fnGetFolder,
    IFileSaveDialog_fnGetCurrentSelection,
    IFileSaveDialog_fnSetFileName,
    IFileSaveDialog_fnGetFileName,
    IFileSaveDialog_fnSetTitle,
    IFileSaveDialog_fnSetOkButtonLabel,
    IFileSaveDialog_fnSetFileNameLabel,
    IFileSaveDialog_fnGetResult,
    IFileSaveDialog_fnAddPlace,
    IFileSaveDialog_fnSetDefaultExtension,
    IFileSaveDialog_fnClose,
    IFileSaveDialog_fnSetClientGuid,
    IFileSaveDialog_fnClearClientData,
    IFileSaveDialog_fnSetFilter,
    IFileSaveDialog_fnSetSaveAsItem,
    IFileSaveDialog_fnSetProperties,
    IFileSaveDialog_fnSetCollectedProperties,
    IFileSaveDialog_fnGetProperties,
    IFileSaveDialog_fnApplyProperties
};

/**************************************************************************
 * IFileDialogCustomize stub implementation (accepts calls gracefully)
 */
static HRESULT WINAPI IFileDialogCustomize_fnQueryInterface(IFileDialogCustomize *iface, REFIID riid, void **ppv)
{
    return IFileDialog2_fnQueryInterface(&impl_from_IFileDialogCustomize(iface)->IFileDialog2_iface, riid, ppv);
}

static ULONG WINAPI IFileDialogCustomize_fnAddRef(IFileDialogCustomize *iface)
{
    return IFileDialog2_fnAddRef(&impl_from_IFileDialogCustomize(iface)->IFileDialog2_iface);
}

static ULONG WINAPI IFileDialogCustomize_fnRelease(IFileDialogCustomize *iface)
{
    return IFileDialog2_fnRelease(&impl_from_IFileDialogCustomize(iface)->IFileDialog2_iface);
}

static HRESULT WINAPI IFileDialogCustomize_fnEnableOpenDropDown(IFileDialogCustomize *iface, DWORD dwIDCtl) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddMenu(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszLabel) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddPushButton(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszLabel) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddComboBox(IFileDialogCustomize *iface, DWORD dwIDCtl) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddRadioButtonList(IFileDialogCustomize *iface, DWORD dwIDCtl) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddCheckButton(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszLabel, BOOL bChecked) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddEditBox(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszText) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddSeparator(IFileDialogCustomize *iface, DWORD dwIDCtl) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddText(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszText) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnSetControlLabel(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszLabel) { return S_OK; }

static HRESULT WINAPI IFileDialogCustomize_fnGetControlState(IFileDialogCustomize *iface, DWORD dwIDCtl, CDCONTROLSTATEF *pdwState)
{
    if (!pdwState) return E_INVALIDARG;
    *pdwState = CDCS_ENABLEDVISIBLE;
    return S_OK;
}

static HRESULT WINAPI IFileDialogCustomize_fnSetControlState(IFileDialogCustomize *iface, DWORD dwIDCtl, CDCONTROLSTATEF dwState) { return S_OK; }

static HRESULT WINAPI IFileDialogCustomize_fnGetEditBoxText(IFileDialogCustomize *iface, DWORD dwIDCtl, WCHAR **ppszText)
{
    if (!ppszText) return E_INVALIDARG;
    *ppszText = CoTaskMemAlloc(sizeof(WCHAR));
    if (!*ppszText) return E_OUTOFMEMORY;
    (*ppszText)[0] = 0;
    return S_OK;
}

static HRESULT WINAPI IFileDialogCustomize_fnSetEditBoxText(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszText) { return S_OK; }

static HRESULT WINAPI IFileDialogCustomize_fnGetCheckButtonState(IFileDialogCustomize *iface, DWORD dwIDCtl, BOOL *pbChecked)
{
    if (!pbChecked) return E_INVALIDARG;
    *pbChecked = FALSE;
    return S_OK;
}

static HRESULT WINAPI IFileDialogCustomize_fnSetCheckButtonState(IFileDialogCustomize *iface, DWORD dwIDCtl, BOOL bChecked) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnAddControlItem(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD dwIDItem, LPCWSTR pszLabel) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnRemoveControlItem(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD dwIDItem) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnRemoveAllControlItems(IFileDialogCustomize *iface, DWORD dwIDCtl) { return S_OK; }

static HRESULT WINAPI IFileDialogCustomize_fnGetControlItemState(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD dwIDItem, CDCONTROLSTATEF *pdwState)
{
    if (!pdwState) return E_INVALIDARG;
    *pdwState = CDCS_ENABLEDVISIBLE;
    return S_OK;
}

static HRESULT WINAPI IFileDialogCustomize_fnSetControlItemState(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD dwIDItem, CDCONTROLSTATEF dwState) { return S_OK; }

static HRESULT WINAPI IFileDialogCustomize_fnGetSelectedControlItem(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD *pdwIDItem)
{
    if (!pdwIDItem) return E_INVALIDARG;
    *pdwIDItem = 0;
    return E_FAIL;
}

static HRESULT WINAPI IFileDialogCustomize_fnSetSelectedControlItem(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD dwIDItem) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnStartVisualGroup(IFileDialogCustomize *iface, DWORD dwIDCtl, LPCWSTR pszLabel) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnEndVisualGroup(IFileDialogCustomize *iface) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnMakeProminent(IFileDialogCustomize *iface, DWORD dwIDCtl) { return S_OK; }
static HRESULT WINAPI IFileDialogCustomize_fnSetControlItemText(IFileDialogCustomize *iface, DWORD dwIDCtl, DWORD dwIDItem, LPCWSTR pszLabel) { return S_OK; }

static const IFileDialogCustomizeVtbl vt_IFileDialogCustomize =
{
    IFileDialogCustomize_fnQueryInterface,
    IFileDialogCustomize_fnAddRef,
    IFileDialogCustomize_fnRelease,
    IFileDialogCustomize_fnEnableOpenDropDown,
    IFileDialogCustomize_fnAddMenu,
    IFileDialogCustomize_fnAddPushButton,
    IFileDialogCustomize_fnAddComboBox,
    IFileDialogCustomize_fnAddRadioButtonList,
    IFileDialogCustomize_fnAddCheckButton,
    IFileDialogCustomize_fnAddEditBox,
    IFileDialogCustomize_fnAddSeparator,
    IFileDialogCustomize_fnAddText,
    IFileDialogCustomize_fnSetControlLabel,
    IFileDialogCustomize_fnGetControlState,
    IFileDialogCustomize_fnSetControlState,
    IFileDialogCustomize_fnGetEditBoxText,
    IFileDialogCustomize_fnSetEditBoxText,
    IFileDialogCustomize_fnGetCheckButtonState,
    IFileDialogCustomize_fnSetCheckButtonState,
    IFileDialogCustomize_fnAddControlItem,
    IFileDialogCustomize_fnRemoveControlItem,
    IFileDialogCustomize_fnRemoveAllControlItems,
    IFileDialogCustomize_fnGetControlItemState,
    IFileDialogCustomize_fnSetControlItemState,
    IFileDialogCustomize_fnGetSelectedControlItem,
    IFileDialogCustomize_fnSetSelectedControlItem,
    IFileDialogCustomize_fnStartVisualGroup,
    IFileDialogCustomize_fnEndVisualGroup,
    IFileDialogCustomize_fnMakeProminent,
    IFileDialogCustomize_fnSetControlItemText
};

/**************************************************************************
 * Constructors
 */
static HRESULT FileDialog_Constructor(IUnknown *pUnkOuter, REFIID riid, void **ppv, enum ITEMDLG_TYPE type)
{
    FileDialogImpl *This;
    HRESULT hr;

    if (!ppv)
        return E_POINTER;
    *ppv = NULL;

    if (pUnkOuter)
        return CLASS_E_NOAGGREGATION;

    This = heap_alloc_zero(sizeof(*This));
    if (!This)
        return E_OUTOFMEMORY;

    This->IFileDialog2_iface.lpVtbl = &vt_IFileDialog2;
    if (type == ITEMDLG_TYPE_OPEN)
    {
        This->u.IFileOpenDialog_iface.lpVtbl = &vt_IFileOpenDialog;
        This->options = FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR;
    }
    else
    {
        This->u.IFileSaveDialog_iface.lpVtbl = &vt_IFileSaveDialog;
        This->options = FOS_OVERWRITEPROMPT | FOS_NOREADONLYRETURN | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    }
    This->IFileDialogCustomize_iface.lpVtbl = &vt_IFileDialogCustomize;
    This->dlg_type = type;
    This->ref = 1;
    This->filetypeindex = 1;
    list_init(&This->events_clients);

    hr = IFileDialog2_QueryInterface(&This->IFileDialog2_iface, riid, ppv);
    IFileDialog2_Release(&This->IFileDialog2_iface);
    return hr;
}

HRESULT FileOpenDialog_Constructor(IUnknown *pUnkOuter, REFIID riid, void **ppv)
{
    return FileDialog_Constructor(pUnkOuter, riid, ppv, ITEMDLG_TYPE_OPEN);
}

HRESULT FileSaveDialog_Constructor(IUnknown *pUnkOuter, REFIID riid, void **ppv)
{
    return FileDialog_Constructor(pUnkOuter, riid, ppv, ITEMDLG_TYPE_SAVE);
}
