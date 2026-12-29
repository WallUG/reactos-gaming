/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     OpenGL driver with the manners of a hardware one, over Mesa
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * Mesa draws on any window. The driver of a card refuses the windows of other
 * processes and presents through D3DKMTPresent. This one does the same, so
 * that the way wined3d deals with it can be tested without the card.
 *
 * It takes the name of the Mesa DLL, that has to be next to it as
 * mesareal.dll. STRICTGL chooses its manners:
 *   (nothing) presents with D3DKMTPresent, hidden windows included
 *   visible   skips the windows that are not visible
 *   never     never presents
 *   draw      draws the frame itself on the window named in the property, for
 *             the systems without a WDDM miniport
 *
 * i686-w64-mingw32-gcc -O1 -Wall -shared -D_WIN32_WINNT=0x600 -DDXGKDDI_INTERFACE_VERSION=0x4002
 *     -DD3D_UMD_INTERFACE_VERSION=0x4002 -D__LIBERNT__ -I <arbol>/sdk/include/wddm
 *     -Wl,--enable-stdcall-fixup -o mesa_llvmpipe.dll strictgl.c strictgl.def -lgdi32
 */

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <winternl.h>

#ifndef _IRQL_requires_max_
#define _IRQL_requires_max_(Irql)
#endif
#ifndef _IRQL_requires_
#define _IRQL_requires_(Irql)
#endif
#ifndef _IRQL_requires_same_
#define _IRQL_requires_same_
#endif

#include <d3dkmthk.h>
#include <GL/gl.h>

#define MODE_WIDTH  640
#define MODE_HEIGHT 480

#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#endif

typedef NTSTATUS (WINAPI *KMT)(void *);
typedef void (WINAPI *BIND)(GLenum, GLuint);

static char Mode[16];
static BOOL Connected;
static D3DKMT_HANDLE Device, Surface;

static FARPROC Mesa(const char *Name)
{
    return GetProcAddress(GetModuleHandleA("mesareal.dll"), Name);
}

static NTSTATUS Kmt(const char *Name, void *Data)
{
    KMT Function = (KMT)GetProcAddress(GetModuleHandleA("gdi32.dll"), Name);

    return Function ? Function(Data) : (NTSTATUS)0xC0000139;
}

static void Connect(void)
{
    D3DKMT_OPENADAPTERFROMHDC Open = {0};
    D3DKMT_CREATEDEVICE Create = {0};
    D3DKMT_CREATESTANDARDALLOCATION Standard = {0};
    D3DDDI_ALLOCATIONINFO Info = {0};
    D3DKMT_CREATEALLOCATION Allocate = {0};
    D3DKMT_SETVIDPNSOURCEOWNER Owner = {0};
    D3DKMT_VIDPNSOURCEOWNER_TYPE Type = D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID Source = 0;

    Connected = TRUE;
    Open.hDc = GetDC(NULL);
    if (Kmt("D3DKMTOpenAdapterFromHdc", &Open)) return;
    ReleaseDC(NULL, Open.hDc);
    Create.hAdapter = Open.hAdapter;
    if (Kmt("D3DKMTCreateDevice", &Create)) return;
    Standard.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
    Standard.ExistingHeapData.Size = MODE_WIDTH * MODE_HEIGHT * 4;
    Info.pSystemMem = VirtualAlloc(NULL, MODE_WIDTH * MODE_HEIGHT * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Allocate.hDevice = Create.hDevice;
    Allocate.pStandardAllocation = &Standard;
    Allocate.NumAllocations = 1;
    Allocate.pAllocationInfo = &Info;
    Allocate.Flags.CreateResource = 1;
    if (Kmt("D3DKMTCreateAllocation", &Allocate)) return;
    Owner.hDevice = Create.hDevice;
    Owner.pType = &Type;
    Owner.pVidPnSourceId = &Source;
    Owner.VidPnSourceCount = 1;
    if (Kmt("D3DKMTSetVidPnSourceOwner", &Owner)) return;
    Device = Create.hDevice;
    Surface = Info.hAllocation;
}

static BOOL Present(HWND Window)
{
    union { D3DKMT_PRESENT Present; BYTE Room[2048]; } Arg;
    RECT Client;

    if (!Connected) Connect();
    if (!Surface) return FALSE;

    GetClientRect(Window, &Client);
    ZeroMemory(&Arg, sizeof(Arg));
    Arg.Present.hDevice = Device;
    Arg.Present.hWindow = Window;
    Arg.Present.hSource = Surface;
    Arg.Present.SrcRect = Client;
    Arg.Present.DstRect = Client;
    Arg.Present.Flags.Blt = 1;
    Arg.Present.Flags.SrcRectValid = 1;
    Arg.Present.Flags.DstRectValid = 1;
    return Kmt("D3DKMTPresent", &Arg) == 0;
}

/* What the card and win32k would do between them */
static void Draw(HWND Window)
{
    HWND Target = GetPropW(Window, L"ReactOSPresentTarget");
    HMODULE Gl = GetModuleHandleA("opengl32.dll");
    void (WINAPI *Read)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) = (void *)GetProcAddress(Gl, "glReadPixels");
    void (WINAPI *Get)(GLenum, GLint *) = (void *)GetProcAddress(Gl, "glGetIntegerv");
    PROC (WINAPI *Proc)(LPCSTR) = (void *)GetProcAddress(Gl, "wglGetProcAddress");
    void (WINAPI *Store)(GLenum, GLint) = (void *)GetProcAddress(Gl, "glPixelStorei");
    static const GLenum Pack[] = { GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_ALIGNMENT };
    BIND Framebuffer = (BIND)Proc("glBindFramebuffer"), Buffer = (BIND)Proc("glBindBuffer");
    GLint OldFramebuffer = 0, OldBuffer = 0, OldPack[4] = {0};
    int i;
    BITMAPINFO Info = { { sizeof(Info.bmiHeader) } };
    RECT Client;
    void *Bits;
    HDC Dc;

    GetClientRect(Window, &Client);
    if (!(Bits = calloc(Client.right * Client.bottom, 4))) return;
    Get(GL_READ_FRAMEBUFFER_BINDING, &OldFramebuffer);
    Get(GL_PIXEL_PACK_BUFFER_BINDING, &OldBuffer);
    if (OldFramebuffer) Framebuffer(GL_READ_FRAMEBUFFER, 0);
    if (OldBuffer) Buffer(GL_PIXEL_PACK_BUFFER, 0);
    for (i = 0; i < 4; i++)
    {
        Get(Pack[i], &OldPack[i]);
        Store(Pack[i], Pack[i] == GL_PACK_ALIGNMENT ? 4 : 0);
    }
    Read(0, 0, Client.right, Client.bottom, 0x80E1 /* GL_BGRA */, GL_UNSIGNED_BYTE, Bits);
    for (i = 0; i < 4; i++) Store(Pack[i], OldPack[i]);
    if (OldFramebuffer) Framebuffer(GL_READ_FRAMEBUFFER, OldFramebuffer);
    if (OldBuffer) Buffer(GL_PIXEL_PACK_BUFFER, OldBuffer);

    Info.bmiHeader.biWidth = Client.right;
    Info.bmiHeader.biHeight = Client.bottom;
    Info.bmiHeader.biPlanes = 1;
    Info.bmiHeader.biBitCount = 32;
    Dc = GetDC(Target ? Target : Window);
    SetDIBitsToDevice(Dc, 0, 0, Client.right, Client.bottom, 0, 0, 0, Client.bottom, Bits, &Info, DIB_RGB_COLORS);
    ReleaseDC(Target ? Target : Window, Dc);
    free(Bits);
    if (Target) SetPropW(Window, L"ReactOSPresentDone", (HANDLE)1);
}

BOOL WINAPI DrvSetPixelFormat(HDC Dc, LONG Format)
{
    DWORD Process = 0;

    GetWindowThreadProcessId(WindowFromDC(Dc), &Process);
    if (Process != GetCurrentProcessId())
    {
        SetLastError(0xC0070006);
        return FALSE;
    }
    return ((BOOL (WINAPI *)(HDC, LONG))Mesa("DrvSetPixelFormat"))(Dc, Format);
}

BOOL WINAPI DrvSwapBuffers(HDC Dc)
{
    HWND Window = WindowFromDC(Dc);

    if (!strcmp(Mode, "draw")) Draw(Window);
    /* Mesa fails when nothing of the window can be seen; a card does not care */
    ((BOOL (WINAPI *)(HDC))Mesa("DrvSwapBuffers"))(Dc);
    if (!strcmp(Mode, "never") || !strcmp(Mode, "draw")) return TRUE;
    if (!strcmp(Mode, "visible") && !IsWindowVisible(Window)) return TRUE;
    return Present(Window);
}

BOOL WINAPI DrvSwapLayerBuffers(HDC Dc, UINT Planes)
{
    return (Planes & 1) ? DrvSwapBuffers(Dc) : TRUE;
}

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(Instance);
        GetEnvironmentVariableA("STRICTGL", Mode, sizeof(Mode));
    }
    return TRUE;
}
