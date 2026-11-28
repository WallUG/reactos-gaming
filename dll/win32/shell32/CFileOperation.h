/*
 * PROJECT:     ReactOS shell32
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Vista+ IFileOperation implementation (CLSID_FileOperation)
 */

#ifndef _CFILEOPERATION_H_
#define _CFILEOPERATION_H_

extern const CLSID CLSID_FileOperation;

class CFileOperation :
    public CComCoClass<CFileOperation, &CLSID_FileOperation>,
    public CComObjectRootEx<CComMultiThreadModelNoCS>,
    public IFileOperation
{
private:
    enum OpType
    {
        OP_RENAME,
        OP_MOVE,
        OP_COPY,
        OP_DELETE,
        OP_NEW
    };

    struct QueuedOp
    {
        OpType type;
        CComPtr<IShellItem> item;
        CComPtr<IShellItem> destFolder;
        CComPtr<IFileOperationProgressSink> itemSink;
        LPWSTR newName;
        LPWSTR templateName;
        DWORD fileAttributes;
        QueuedOp *next;

        QueuedOp() : type(OP_MOVE), newName(NULL), templateName(NULL), fileAttributes(0), next(NULL) {}
        ~QueuedOp()
        {
            if (newName) HeapFree(GetProcessHeap(), 0, newName);
            if (templateName) HeapFree(GetProcessHeap(), 0, templateName);
        }
    };

    struct SinkNode
    {
        CComPtr<IFileOperationProgressSink> sink;
        DWORD cookie;
        SinkNode *next;
    };

    DWORD m_dwFlags;
    HWND m_hwndOwner;
    BOOL m_bAborted;
    DWORD m_dwNextCookie;
    QueuedOp *m_pOpHead;
    QueuedOp *m_pOpTail;
    SinkNode *m_pSinks;

    void ClearOps();
    void ClearSinks();
    void AppendOp(QueuedOp *op);
    HRESULT QueueItemsFromUnknown(IUnknown *punkItems, OpType type, IShellItem *psiDest, LPCWSTR pszNewName);
    HRESULT ExecuteOp(QueuedOp *op);
    HRESULT RunSHFileOp(UINT wFunc, LPCWSTR pszFrom, LPCWSTR pszTo);

public:
    CFileOperation();
    ~CFileOperation();

    STDMETHOD(Advise)(IFileOperationProgressSink *pfops, DWORD *pdwCookie) override;
    STDMETHOD(Unadvise)(DWORD dwCookie) override;
    STDMETHOD(SetOperationFlags)(DWORD dwOperationFlags) override;
    STDMETHOD(SetProgressMessage)(LPCWSTR pszMessage) override;
    STDMETHOD(SetProgressDialog)(IOperationsProgressDialog *popd) override;
    STDMETHOD(SetProperties)(IPropertyChangeArray *pproparray) override;
    STDMETHOD(SetOwnerWindow)(HWND hwndOwner) override;
    STDMETHOD(ApplyPropertiesToItem)(IShellItem *psiItem) override;
    STDMETHOD(ApplyPropertiesToItems)(IUnknown *punkItems) override;
    STDMETHOD(RenameItem)(IShellItem *psiItem, LPCWSTR pszNewName, IFileOperationProgressSink *pfopsItem) override;
    STDMETHOD(RenameItems)(IUnknown *pUnkItems, LPCWSTR pszNewName) override;
    STDMETHOD(MoveItem)(IShellItem *psiItem, IShellItem *psiDestinationFolder, LPCWSTR pszNewName, IFileOperationProgressSink *pfopsItem) override;
    STDMETHOD(MoveItems)(IUnknown *punkItems, IShellItem *psiDestinationFolder) override;
    STDMETHOD(CopyItem)(IShellItem *psiItem, IShellItem *psiDestinationFolder, LPCWSTR pszCopyName, IFileOperationProgressSink *pfopsItem) override;
    STDMETHOD(CopyItems)(IUnknown *punkItems, IShellItem *psiDestinationFolder) override;
    STDMETHOD(DeleteItem)(IShellItem *psiItem, IFileOperationProgressSink *pfopsItem) override;
    STDMETHOD(DeleteItems)(IUnknown *punkItems) override;
    STDMETHOD(NewItem)(IShellItem *psiDestinationFolder, DWORD dwFileAttributes, LPCWSTR pszName, LPCWSTR pszTemplateName, IFileOperationProgressSink *pfopsItem) override;
    STDMETHOD(PerformOperations)() override;
    STDMETHOD(GetAnyOperationsAborted)(BOOL *pfAnyOperationsAborted) override;

DECLARE_REGISTRY_RESOURCEID(IDR_FILEOPERATION)
DECLARE_NOT_AGGREGATABLE(CFileOperation)

DECLARE_PROTECT_FINAL_CONSTRUCT()

BEGIN_COM_MAP(CFileOperation)
    COM_INTERFACE_ENTRY_IID(IID_IFileOperation, IFileOperation)
END_COM_MAP()
};

#endif /* _CFILEOPERATION_H_ */
