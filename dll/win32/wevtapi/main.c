/*
 * PROJECT:     ReactOS Eventing Consumption and Configuration API (wevtapi)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Windows Vista+ Eventing API (Evt*) stubs for NT6 compatibility
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winerror.h>
#include <wine/debug.h>

WINE_DEFAULT_DEBUG_CHANNEL(wevtapi);

typedef HANDLE EVT_HANDLE;
typedef HANDLE *PEVT_HANDLE;

#define WEVTAPI_DUMMY_ENUM_HANDLE   ((EVT_HANDLE)(ULONG_PTR)0x57455601)
#define WEVTAPI_DUMMY_QUERY_HANDLE  ((EVT_HANDLE)(ULONG_PTR)0x57455602)
#define WEVTAPI_DUMMY_CONFIG_HANDLE ((EVT_HANDLE)(ULONG_PTR)0x57455603)
#define WEVTAPI_DUMMY_SESS_HANDLE   ((EVT_HANDLE)(ULONG_PTR)0x57455604)

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    UNREFERENCED_PARAMETER(lpvReserved);

    if (fdwReason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(hinstDLL);

    return TRUE;
}

BOOL WINAPI EvtClose(EVT_HANDLE Object)
{
    TRACE("(%p)\n", Object);
    return TRUE;
}

BOOL WINAPI EvtCancel(EVT_HANDLE Object)
{
    TRACE("(%p)\n", Object);
    return TRUE;
}

EVT_HANDLE WINAPI EvtOpenSession(DWORD LoginClass, PVOID Login, DWORD Timeout, DWORD Flags)
{
    FIXME("(%lu, %p, %lu, 0x%lx) stub\n", LoginClass, Login, Timeout, Flags);
    return WEVTAPI_DUMMY_SESS_HANDLE;
}

EVT_HANDLE WINAPI EvtOpenChannelEnum(EVT_HANDLE Session, DWORD Flags)
{
    FIXME("(%p, 0x%lx) stub\n", Session, Flags);
    return WEVTAPI_DUMMY_ENUM_HANDLE;
}

BOOL WINAPI EvtNextChannelPath(EVT_HANDLE ChannelEnum, DWORD ChannelPathBufferSize,
                               LPWSTR ChannelPathBuffer, PDWORD ChannelPathBufferUsed)
{
    UNREFERENCED_PARAMETER(ChannelEnum);
    UNREFERENCED_PARAMETER(ChannelPathBufferSize);
    UNREFERENCED_PARAMETER(ChannelPathBuffer);
    if (ChannelPathBufferUsed)
        *ChannelPathBufferUsed = 0;
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}

EVT_HANDLE WINAPI EvtOpenPublisherEnum(EVT_HANDLE Session, DWORD Flags)
{
    FIXME("(%p, 0x%lx) stub\n", Session, Flags);
    return WEVTAPI_DUMMY_ENUM_HANDLE;
}

BOOL WINAPI EvtNextPublisherId(EVT_HANDLE PublisherEnum, DWORD PublisherIdBufferSize,
                               LPWSTR PublisherIdBuffer, PDWORD PublisherIdBufferUsed)
{
    UNREFERENCED_PARAMETER(PublisherEnum);
    UNREFERENCED_PARAMETER(PublisherIdBufferSize);
    UNREFERENCED_PARAMETER(PublisherIdBuffer);
    if (PublisherIdBufferUsed)
        *PublisherIdBufferUsed = 0;
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}

EVT_HANDLE WINAPI EvtOpenChannelConfig(EVT_HANDLE Session, LPCWSTR ChannelPath, DWORD Flags)
{
    FIXME("(%p, %s, 0x%lx) stub\n", Session, debugstr_w(ChannelPath), Flags);
    return WEVTAPI_DUMMY_CONFIG_HANDLE;
}

BOOL WINAPI EvtSaveChannelConfig(EVT_HANDLE ChannelConfig, DWORD Flags)
{
    FIXME("(%p, 0x%lx) stub\n", ChannelConfig, Flags);
    return TRUE;
}

BOOL WINAPI EvtSetChannelConfigProperty(EVT_HANDLE ChannelConfig, DWORD PropertyId,
                                        DWORD Flags, PVOID PropertyValue)
{
    FIXME("(%p, %lu, 0x%lx, %p) stub\n", ChannelConfig, PropertyId, Flags, PropertyValue);
    return TRUE;
}

BOOL WINAPI EvtGetChannelConfigProperty(EVT_HANDLE ChannelConfig, DWORD PropertyId,
                                        DWORD Flags, DWORD PropertyValueBufferSize,
                                        PVOID PropertyValueBuffer, PDWORD PropertyValueBufferUsed)
{
    FIXME("(%p, %lu, 0x%lx, %lu, %p, %p) stub\n",
          ChannelConfig, PropertyId, Flags, PropertyValueBufferSize,
          PropertyValueBuffer, PropertyValueBufferUsed);
    if (PropertyValueBufferUsed)
        *PropertyValueBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

EVT_HANDLE WINAPI EvtOpenPublisherMetadata(EVT_HANDLE Session, LPCWSTR PublisherId,
                                           LPCWSTR LogFilePath, LCID Locale, DWORD Flags)
{
    FIXME("(%p, %s, %s, 0x%lx, 0x%lx) stub\n",
          Session, debugstr_w(PublisherId), debugstr_w(LogFilePath), Locale, Flags);
    SetLastError(ERROR_FILE_NOT_FOUND);
    return NULL;
}

BOOL WINAPI EvtGetPublisherMetadataProperty(EVT_HANDLE PublisherMetadata, DWORD PropertyId,
                                            DWORD Flags, DWORD PublisherMetadataPropertyBufferSize,
                                            PVOID PublisherMetadataPropertyBuffer,
                                            PDWORD PublisherMetadataPropertyBufferUsed)
{
    UNREFERENCED_PARAMETER(PublisherMetadata);
    UNREFERENCED_PARAMETER(PropertyId);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(PublisherMetadataPropertyBufferSize);
    UNREFERENCED_PARAMETER(PublisherMetadataPropertyBuffer);
    if (PublisherMetadataPropertyBufferUsed)
        *PublisherMetadataPropertyBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

EVT_HANDLE WINAPI EvtOpenEventMetadataEnum(EVT_HANDLE PublisherMetadata, DWORD Flags)
{
    FIXME("(%p, 0x%lx) stub\n", PublisherMetadata, Flags);
    return WEVTAPI_DUMMY_ENUM_HANDLE;
}

EVT_HANDLE WINAPI EvtNextEventMetadata(EVT_HANDLE EventMetadataEnum, DWORD Flags)
{
    UNREFERENCED_PARAMETER(EventMetadataEnum);
    UNREFERENCED_PARAMETER(Flags);
    SetLastError(ERROR_NO_MORE_ITEMS);
    return NULL;
}

BOOL WINAPI EvtGetEventMetadataProperty(EVT_HANDLE EventMetadata, DWORD PropertyId,
                                        DWORD Flags, DWORD EventMetadataPropertyBufferSize,
                                        PVOID EventMetadataPropertyBuffer,
                                        PDWORD EventMetadataPropertyBufferUsed)
{
    UNREFERENCED_PARAMETER(EventMetadata);
    UNREFERENCED_PARAMETER(PropertyId);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(EventMetadataPropertyBufferSize);
    UNREFERENCED_PARAMETER(EventMetadataPropertyBuffer);
    if (EventMetadataPropertyBufferUsed)
        *EventMetadataPropertyBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

EVT_HANDLE WINAPI EvtQuery(EVT_HANDLE Session, LPCWSTR Path, LPCWSTR Query, DWORD Flags)
{
    FIXME("(%p, %s, %s, 0x%lx) stub\n", Session, debugstr_w(Path), debugstr_w(Query), Flags);
    return WEVTAPI_DUMMY_QUERY_HANDLE;
}

BOOL WINAPI EvtNext(EVT_HANDLE ResultSet, DWORD EventsSize, PEVT_HANDLE Events,
                    DWORD Timeout, DWORD Flags, PDWORD Returned)
{
    UNREFERENCED_PARAMETER(ResultSet);
    UNREFERENCED_PARAMETER(EventsSize);
    UNREFERENCED_PARAMETER(Events);
    UNREFERENCED_PARAMETER(Timeout);
    UNREFERENCED_PARAMETER(Flags);
    if (Returned)
        *Returned = 0;
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}

BOOL WINAPI EvtSeek(EVT_HANDLE ResultSet, LONGLONG Position, EVT_HANDLE Bookmark,
                    DWORD Timeout, DWORD Flags)
{
    FIXME("(%p, %I64d, %p, %lu, 0x%lx) stub\n", ResultSet, Position, Bookmark, Timeout, Flags);
    return TRUE;
}

EVT_HANDLE WINAPI EvtSubscribe(EVT_HANDLE Session, HANDLE SignalEvent, LPCWSTR ChannelPath,
                               LPCWSTR Query, EVT_HANDLE Bookmark, PVOID Context,
                               PVOID Callback, DWORD Flags)
{
    FIXME("(%p, %p, %s, %s, %p, %p, %p, 0x%lx) stub\n",
          Session, SignalEvent, debugstr_w(ChannelPath), debugstr_w(Query),
          Bookmark, Context, Callback, Flags);
    return WEVTAPI_DUMMY_QUERY_HANDLE;
}

EVT_HANDLE WINAPI EvtCreateRenderContext(DWORD ValuePathsCount, LPCWSTR *ValuePaths, DWORD Flags)
{
    FIXME("(%lu, %p, 0x%lx) stub\n", ValuePathsCount, ValuePaths, Flags);
    return WEVTAPI_DUMMY_CONFIG_HANDLE;
}

BOOL WINAPI EvtRender(EVT_HANDLE Context, EVT_HANDLE Fragment, DWORD Flags,
                      DWORD BufferSize, PVOID Buffer, PDWORD BufferUsed, PDWORD PropertyCount)
{
    FIXME("(%p, %p, 0x%lx, %lu, %p, %p, %p) stub\n",
          Context, Fragment, Flags, BufferSize, Buffer, BufferUsed, PropertyCount);
    if (BufferUsed)
        *BufferUsed = 0;
    if (PropertyCount)
        *PropertyCount = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

BOOL WINAPI EvtFormatMessage(EVT_HANDLE PublisherMetadata, EVT_HANDLE Event, DWORD MessageId,
                             DWORD ValueCount, PVOID Values, DWORD Flags,
                             DWORD BufferSize, LPWSTR Buffer, PDWORD BufferUsed)
{
    UNREFERENCED_PARAMETER(PublisherMetadata);
    UNREFERENCED_PARAMETER(Event);
    UNREFERENCED_PARAMETER(MessageId);
    UNREFERENCED_PARAMETER(ValueCount);
    UNREFERENCED_PARAMETER(Values);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(BufferSize);
    UNREFERENCED_PARAMETER(Buffer);
    if (BufferUsed)
        *BufferUsed = 0;
    SetLastError(ERROR_EVT_MESSAGE_NOT_FOUND);
    return FALSE;
}

EVT_HANDLE WINAPI EvtOpenLog(EVT_HANDLE Session, LPCWSTR Path, DWORD Flags)
{
    FIXME("(%p, %s, 0x%lx) stub\n", Session, debugstr_w(Path), Flags);
    return WEVTAPI_DUMMY_CONFIG_HANDLE;
}

BOOL WINAPI EvtGetLogInfo(EVT_HANDLE Log, DWORD PropertyId, DWORD PropertyValueBufferSize,
                          PVOID PropertyValueBuffer, PDWORD PropertyValueBufferUsed)
{
    UNREFERENCED_PARAMETER(Log);
    UNREFERENCED_PARAMETER(PropertyId);
    UNREFERENCED_PARAMETER(PropertyValueBufferSize);
    UNREFERENCED_PARAMETER(PropertyValueBuffer);
    if (PropertyValueBufferUsed)
        *PropertyValueBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

BOOL WINAPI EvtClearLog(EVT_HANDLE Session, LPCWSTR ChannelPath, LPCWSTR TargetFilePath, DWORD Flags)
{
    FIXME("(%p, %s, %s, 0x%lx) stub\n", Session, debugstr_w(ChannelPath), debugstr_w(TargetFilePath), Flags);
    return TRUE;
}

BOOL WINAPI EvtExportLog(EVT_HANDLE Session, LPCWSTR Path, LPCWSTR Query,
                         LPCWSTR TargetFilePath, DWORD Flags)
{
    FIXME("(%p, %s, %s, %s, 0x%lx) stub\n",
          Session, debugstr_w(Path), debugstr_w(Query), debugstr_w(TargetFilePath), Flags);
    return TRUE;
}

BOOL WINAPI EvtArchiveExportedLog(EVT_HANDLE Session, LPCWSTR LogFilePath, LCID Locale, DWORD Flags)
{
    FIXME("(%p, %s, 0x%lx, 0x%lx) stub\n", Session, debugstr_w(LogFilePath), Locale, Flags);
    return TRUE;
}

EVT_HANDLE WINAPI EvtCreateBookmark(LPCWSTR BookmarkXml)
{
    FIXME("(%s) stub\n", debugstr_w(BookmarkXml));
    return WEVTAPI_DUMMY_CONFIG_HANDLE;
}

BOOL WINAPI EvtUpdateBookmark(EVT_HANDLE Bookmark, EVT_HANDLE Event)
{
    FIXME("(%p, %p) stub\n", Bookmark, Event);
    return TRUE;
}

BOOL WINAPI EvtGetEventInfo(EVT_HANDLE Event, DWORD PropertyId, DWORD PropertyValueBufferSize,
                            PVOID PropertyValueBuffer, PDWORD PropertyValueBufferUsed)
{
    UNREFERENCED_PARAMETER(Event);
    UNREFERENCED_PARAMETER(PropertyId);
    UNREFERENCED_PARAMETER(PropertyValueBufferSize);
    UNREFERENCED_PARAMETER(PropertyValueBuffer);
    if (PropertyValueBufferUsed)
        *PropertyValueBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

BOOL WINAPI EvtGetQueryInfo(EVT_HANDLE QueryOrSubscription, DWORD PropertyId,
                            DWORD PropertyValueBufferSize, PVOID PropertyValueBuffer,
                            PDWORD PropertyValueBufferUsed)
{
    UNREFERENCED_PARAMETER(QueryOrSubscription);
    UNREFERENCED_PARAMETER(PropertyId);
    UNREFERENCED_PARAMETER(PropertyValueBufferSize);
    UNREFERENCED_PARAMETER(PropertyValueBuffer);
    if (PropertyValueBufferUsed)
        *PropertyValueBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

BOOL WINAPI EvtGetObjectArraySize(EVT_HANDLE ObjectArray, PDWORD ObjectArraySize)
{
    UNREFERENCED_PARAMETER(ObjectArray);
    if (ObjectArraySize)
        *ObjectArraySize = 0;
    return TRUE;
}

BOOL WINAPI EvtGetObjectArrayProperty(EVT_HANDLE ObjectArray, DWORD PropertyId, DWORD ArrayIndex,
                                      DWORD Flags, DWORD PropertyValueBufferSize,
                                      PVOID PropertyValueBuffer, PDWORD PropertyValueBufferUsed)
{
    UNREFERENCED_PARAMETER(ObjectArray);
    UNREFERENCED_PARAMETER(PropertyId);
    UNREFERENCED_PARAMETER(ArrayIndex);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(PropertyValueBufferSize);
    UNREFERENCED_PARAMETER(PropertyValueBuffer);
    if (PropertyValueBufferUsed)
        *PropertyValueBufferUsed = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

BOOL WINAPI EvtGetExtendedStatus(DWORD BufferSize, LPWSTR Buffer, PDWORD BufferUsed)
{
    if (BufferUsed)
        *BufferUsed = 1;
    if (Buffer && BufferSize > 0)
        Buffer[0] = L'\0';
    return TRUE;
}
