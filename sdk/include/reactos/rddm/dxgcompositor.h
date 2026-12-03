/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The contract of the compositor handover of dxgkrnl (R4b)
 * COPYRIGHT:   Copyright 2026 ReactOS contributors
 */

#pragma once

/*
 * The contract of the handover between dxgkrnl and the compositor.
 *
 * The compositor (the DWM) and the client that presents are different
 * processes, so the frame has to travel through shared memory. This header is
 * the only description of that contract, and it is included by the three
 * parts of it (the kernel, the compositor module and the test), so that there
 * is no copy of the layout anywhere.
 *
 * It has to be included after windows.h (user mode) or ntddk.h (kernel mode):
 * the types it uses (ULONG, LONG, PVOID) come from there.
 */

/*
 * The IOCTL codes of the registration. They are written with the arithmetic
 * of CTL_CODE (FILE_DEVICE_VIDEO is 0x23, METHOD_BUFFERED is 0 and
 * FILE_ANY_ACCESS is 0) so that this header does not depend on the order of
 * the includes, and so that it means the same in user mode and in kernel
 * mode (where CTL_CODE lives in a different header).
 *
 * The method has to be METHOD_BUFFERED (0) and not METHOD_NEITHER (3): the
 * driver reads the registration from Irp->AssociatedIrp.SystemBuffer, and the
 * I/O manager only allocates that buffer for the buffered method. With
 * METHOD_NEITHER the payload travels in Irp->UserBuffer and the driver would
 * see a null buffer.
 */
#define DXGKRNL_COMPOSITOR_IOCTL(code) \
    (((0x23UL) << 16) | ((0UL) << 14) | (((ULONG)(code)) << 2) | (0UL))

/*
 * The compositor registers itself with the kernel and gives it the two
 * events of the handover. The kernel references them (it does not copy
 * anything), so it can signal "there is a frame" and wait for "the frame is
 * composed" from the context of the client that presents.
 */
#define IOCTL_DXGKRNL_COMPOSITOR_REGISTER \
    DXGKRNL_COMPOSITOR_IOCTL(0x11)

#define IOCTL_DXGKRNL_COMPOSITOR_UNREGISTER \
    DXGKRNL_COMPOSITOR_IOCTL(0x12)

/* Notify a completed update of a per-window shared surface. */
#define IOCTL_DXGKRNL_COMPOSITOR_UPDATE \
    DXGKRNL_COMPOSITOR_IOCTL(0x13)

/* Experimental composition state: OFF by default, changed by the owner. */
#define IOCTL_DXGKRNL_COMPOSITOR_SET_STATE \
    DXGKRNL_COMPOSITOR_IOCTL(0x14)
#define IOCTL_DXGKRNL_COMPOSITOR_GET_STATE \
    DXGKRNL_COMPOSITOR_IOCTL(0x15)

/* Present a completed scene without a second handover or another frame wait. */
#define IOCTL_DXGKRNL_COMPOSITOR_PRESENT \
    DXGKRNL_COMPOSITOR_IOCTL(0x16)

typedef struct _DXGKRNL_COMPOSITOR_PRESENT
{
    ULONG Size;
    ULONG Width;
    ULONG Height;
    ULONG Sequence;
} DXGKRNL_COMPOSITOR_PRESENT, *PDXGKRNL_COMPOSITOR_PRESENT;

typedef struct _DXGKRNL_COMPOSITOR_SET_STATE
{
    ULONG Size;
    ULONG Enabled;
} DXGKRNL_COMPOSITOR_SET_STATE, *PDXGKRNL_COMPOSITOR_SET_STATE;

typedef struct _DXGKRNL_COMPOSITOR_STATE
{
    ULONG Size;
    ULONG Registered;
    ULONG Enabled;
    ULONG Sequence;
} DXGKRNL_COMPOSITOR_STATE, *PDXGKRNL_COMPOSITOR_STATE;

typedef struct _DXGKRNL_COMPOSITOR_UPDATE
{
    ULONG Size;
    ULONG WindowHandle;
    ULONG UpdateIdLow;
    ULONG UpdateIdHigh;
} DXGKRNL_COMPOSITOR_UPDATE, *PDXGKRNL_COMPOSITOR_UPDATE;

/*
 * The registration: the handles of the two events. They are PVOID and not
 * HANDLE because this header is shared between user mode and kernel mode.
 *
 * The two events of the screen (R5) came later: the compositor is the owner
 * of the screen of the desktop, and the kernel tells it when the screen is
 * lost (a client took it) and when it is gained back (the client released
 * it). The Size field is the version of the contract: the kernel rejects a
 * registration whose size it does not know.
 */
typedef struct _DXGKRNL_COMPOSITOR_REGISTRATION
{
    ULONG Size;
    PVOID FrameReadyEvent;
    PVOID FrameComposedEvent;
    /* The screen of the desktop: lost and gained (R5). */
    PVOID ScreenLostEvent;
    PVOID ScreenGainedEvent;
} DXGKRNL_COMPOSITOR_REGISTRATION, *PDXGKRNL_COMPOSITOR_REGISTRATION;

/*
 * The magic of the descriptor of the handover.
 */
#define DXGKRNL_REDIRECTION_MAGIC 0x4d445257 /* 'RWDM' */

/*
 * A rectangle of the handover. It is not the RECT of the SDK because this
 * header has to mean the same in user mode and in kernel mode.
 */
typedef struct _DXGKRNL_REDIRECTION_RECT
{
    LONG Left;
    LONG Top;
    LONG Right;
    LONG Bottom;
} DXGKRNL_REDIRECTION_RECT, *PDXGKRNL_REDIRECTION_RECT;

/*
 * The descriptor of the handover: the header of the shared section. The
 * client writes it before presenting (it knows the rectangles it asked for)
 * and the compositor reads it when the kernel says that there is a frame.
 */
typedef struct _DXGKRNL_REDIRECTION_HEADER
{
    ULONG Magic;
    ULONG Size;
    ULONG Sequence;
    ULONG Width;
    ULONG Height;
    ULONG BytesPerPixel;
    LONG Pitch;
    DXGKRNL_REDIRECTION_RECT SourceRect;
    DXGKRNL_REDIRECTION_RECT TargetRect;
    /*
     * When these are nonzero, the control section identifies a per-window
     * section named DxgKrnlWindowSurface_%08lx_%08x. A zero pair keeps the
     * original single-section handover as fallback.
     */
    ULONG WindowProcessId;
    ULONG WindowHandle;
    /*
     * The compositor writes here the sequence of the frame it composed and
     * how many frames it has composed. The client reads them to know that
     * the handover happened (and this is the only way it can know it: the
     * compositor is another process).
     */
    ULONG ComposedSequence;
    ULONG ComposedCount;
    /*
     * The handover of the screen (R5): how many times the compositor has
     * lost the screen (a client took it in exclusive) and how many times it
     * has got it back (the client released it). The compositor counts them
     * when the kernel tells it, and the client reads them to know that the
     * handover of the ownership happened.
     */
    ULONG ScreenLostCount;
    ULONG ScreenGainedCount;
} DXGKRNL_REDIRECTION_HEADER, *PDXGKRNL_REDIRECTION_HEADER;

/*
 * The pixels of the surface do **not** start at the beginning of the section:
 * the descriptor of the handover is there.
 *
 * They can not share the bytes: the compositor copies the source rectangle to
 * the destination rectangle **inside** the same surface, so a destination
 * rectangle that starts at (0,0) would write over the descriptor, and the
 * descriptor would be read again in the next iteration of the copy (with the
 * rectangles of a corrupted descriptor, and a crash).
 *
 * So the section is laid out like this:
 *
 *   offset 0                             the descriptor (DXGKRNL_REDIRECTION_HEADER)
 *   offset DXGKRNL_REDIRECTION_PIXEL_OFFSET   the pixels (Width * Height * BytesPerPixel)
 *
 * The offset is a constant of the contract (not the size of the descriptor)
 * so that the three parts of the handover agree on it without having to
 * calculate anything, and so that the pixels start in a cache line boundary.
 */
#define DXGKRNL_REDIRECTION_PIXEL_OFFSET 256

/* The offset has to leave room for the whole descriptor. */
typedef char DXGKRNL_REDIRECTION_PIXEL_OFFSET_IS_ENOUGH[
    (DXGKRNL_REDIRECTION_PIXEL_OFFSET >= (int)sizeof(DXGKRNL_REDIRECTION_HEADER)) ? 1 : -1];
