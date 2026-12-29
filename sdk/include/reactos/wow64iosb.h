/*
 * PROJECT:     ReactOS Gaming (NT6) WoW64
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     How a WoW64 thunk hands the kernel the IO_STATUS_BLOCK32 of its caller
 *
 * A WoW64 thunk passes a native IO_STATUS_BLOCK whose Pointer is the
 * IO_STATUS_BLOCK32 of the 32-bit caller and whose Information is
 * WOW64_IOSB32_TAG. A request that completes while the call is in progress
 * writes the native block, which the thunk copies to the 32-bit one when the
 * call returns. A request on a file opened for asynchronous I/O can complete
 * after the thunk returned: the kernel takes the 32-bit block when the
 * request is made and completes into it (IopCaptureWow64IoStatusBlock). The
 * tag keeps native code of a WoW64 process, whose blocks carry no 32-bit
 * one, out of that path.
 */

#ifndef _REACTOS_WOW64IOSB_H_
#define _REACTOS_WOW64IOSB_H_

#define WOW64_IOSB32_TAG ((ULONG_PTR)0x4253494F34365757ULL) /* "WW64OISB" */

#endif /* _REACTOS_WOW64IOSB_H_ */
