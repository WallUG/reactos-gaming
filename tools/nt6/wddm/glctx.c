/*
 * PROJECT:     ReactOS Gaming NT6 tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Moving an OpenGL context between windows, threads and lists
 *
 * One context on several windows is what Direct3D does (wined3d), and the
 * game engines with an editor or several views.
 *
 * i686-w64-mingw32-gcc   -O2 -Wall -o glctx32.exe glctx.c -lopengl32 -lgdi32
 * x86_64-w64-mingw32-gcc -O2 -Wall -o glctx64.exe glctx.c -lopengl32 -lgdi32
 */
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>

#define RED   RGB(255, 0, 0)
#define GREEN RGB(0, 255, 0)
#define BLUE  RGB(0, 0, 255)

static int Tests, Failures;
static const char *Kind = "";

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d (%s): ", __LINE__, Kind); printf(__VA_ARGS__); } } while (0)

static HWND Window(int X, int Y, int Width, int Height, DWORD Style, const char *Class)
{
    HWND Result = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, Class, "", WS_POPUP | Style, X, Y, Width, Height, NULL, NULL, NULL, NULL);

    UpdateWindow(Result);
    return Result;
}

static COLORREF Center(HWND Target)
{
    HDC Dc = GetDC(NULL);
    COLORREF Color;
    RECT Rect;

    GetWindowRect(Target, &Rect);
    Color = GetPixel(Dc, (Rect.left + Rect.right) / 2, (Rect.top + Rect.bottom) / 2);
    ReleaseDC(NULL, Dc);
    return Color;
}

static void Paint(HDC Dc, COLORREF Color)
{
    glClearColor(GetRValue(Color) / 255.f, GetGValue(Color) / 255.f, GetBValue(Color) / 255.f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ok(SwapBuffers(Dc), "SwapBuffers: error %lu\n", GetLastError());
}

/* The first (or the second) double buffered format of the kind asked for */
static int Format(HDC Dc, BOOL Software, int Skip)
{
    PIXELFORMATDESCRIPTOR Pfd;
    int i, Count = DescribePixelFormat(Dc, 1, sizeof(Pfd), NULL);

    for (i = 1; i <= Count; i++)
    {
        DescribePixelFormat(Dc, i, sizeof(Pfd), &Pfd);
        if (Pfd.iPixelType != PFD_TYPE_RGBA || Pfd.cColorBits < 24 || !(Pfd.dwFlags & PFD_DOUBLEBUFFER)
                || !(Pfd.dwFlags & PFD_DRAW_TO_WINDOW) || !(Pfd.dwFlags & PFD_SUPPORT_OPENGL)) continue;
        if (!!(Pfd.dwFlags & PFD_GENERIC_FORMAT) != Software) continue;
        if (!Skip--) return i;
    }
    return 0;
}

static void SetFormat(HDC Dc, int Number)
{
    PIXELFORMATDESCRIPTOR Pfd = { sizeof(Pfd) };

    ok(SetPixelFormat(Dc, Number, &Pfd), "SetPixelFormat %d: error %lu\n", Number, GetLastError());
}

struct THREAD { HDC Dc; HGLRC Context; BOOL Result; DWORD Error; };

static DWORD WINAPI Take(void *Param)
{
    struct THREAD *Data = Param;

    SetLastError(0);
    Data->Result = wglMakeCurrent(Data->Dc, Data->Context);
    Data->Error = GetLastError();
    if (Data->Result) wglMakeCurrent(NULL, NULL);
    return 0;
}

static struct THREAD OtherThread(HDC Dc, HGLRC Context)
{
    struct THREAD Data = { Dc, Context };
    HANDLE Thread = CreateThread(NULL, 0, Take, &Data, 0, NULL);

    WaitForSingleObject(Thread, 10000);
    CloseHandle(Thread);
    return Data;
}

static void Test(BOOL Software)
{
    BOOL (WINAPI *MakeRead)(HDC, HDC, HGLRC);
    HWND A, B, C, D;
    HDC DcA, DcB, DcC, DcD, Old;
    HGLRC Context, Other;
    struct THREAD Thread;
    GLint View[4];
    int Number, Second, i;
    BYTE Pixel[4];

    Kind = Software ? "programa" : "controlador";
    A = Window(20, 20, 160, 120, WS_VISIBLE, "glctx");
    B = Window(200, 20, 200, 100, WS_VISIBLE, "glctx");
    DcA = GetDC(A);
    DcB = GetDC(B);
    if (!(Number = Format(DcA, Software, 0)))
    {
        printf("sin formatos de tipo %s\n", Kind);
        goto Done;
    }
    SetFormat(DcA, Number);
    SetFormat(DcB, Number);
    Context = wglCreateContext(DcA);
    ok(Context != NULL, "wglCreateContext: error %lu\n", GetLastError());

    /* One context, two windows, without letting it go in between */
    ok(wglMakeCurrent(DcA, Context), "en A: error %lu\n", GetLastError());
    printf("%s: formato %d, %s\n", Kind, Number, glGetString(GL_RENDERER));
    glGetIntegerv(GL_VIEWPORT, View);
    ok(View[2] == 160 && View[3] == 120, "vista inicial de %dx%d\n", View[2], View[3]);
    Paint(DcA, RED);
    ok(Center(A) == RED, "A: color %#lx\n", Center(A));
    ok(wglMakeCurrent(DcB, Context), "en B: error %lu\n", GetLastError());
    ok(wglGetCurrentDC() == DcB, "el DC actual no es el de B\n");
    ok(wglGetCurrentContext() == Context, "el contexto actual no es el pedido\n");
    Paint(DcB, BLUE);
    ok(Center(B) == BLUE, "B: color %#lx\n", Center(B));
    ok(Center(A) == RED, "A cambia al pintar en B: color %#lx\n", Center(A));
    for (i = 0; i < 6; i++)
    {
        COLORREF Color = i & 2 ? GREEN : BLUE;
        HWND Target = i & 1 ? B : A;
        HDC Dc = i & 1 ? DcB : DcA;

        ok(wglMakeCurrent(Dc, Context), "vuelta %d: error %lu\n", i, GetLastError());
        Paint(Dc, Color);
        ok(Center(Target) == Color, "vuelta %d: color %#lx\n", i, Center(Target));
    }

    /* The same again: what is drawn and the state stay */
    ok(wglMakeCurrent(DcA, Context), "en A: error %lu\n", GetLastError());
    glViewport(3, 4, 50, 60);
    glClearColor(1, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ok(wglMakeCurrent(DcA, Context), "repetido: error %lu\n", GetLastError());
    glGetIntegerv(GL_VIEWPORT, View);
    ok(View[0] == 3 && View[1] == 4 && View[2] == 50 && View[3] == 60, "vista de %d,%d %dx%d\n", View[0], View[1], View[2], View[3]);
    ZeroMemory(Pixel, sizeof(Pixel));
    glReadPixels(10, 10, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, Pixel);
    ok(Pixel[0] == 255 && !Pixel[1] && !Pixel[2], "se pierde lo dibujado: %u,%u,%u\n", Pixel[0], Pixel[1], Pixel[2]);

    /* A context belongs to one thread */
    Thread = OtherThread(DcB, Context);
    ok(!Thread.Result && Thread.Error == ERROR_BUSY, "otro hilo lo toma: %d, error %lu\n", Thread.Result, Thread.Error);
    ok(wglMakeCurrent(DcB, Context), "en B: error %lu\n", GetLastError());
    Thread = OtherThread(DcA, Context);
    ok(!Thread.Result && Thread.Error == ERROR_BUSY, "tras cambiar de ventana lo toma: %d, error %lu\n", Thread.Result, Thread.Error);
    ok(wglMakeCurrent(NULL, NULL), "soltar: error %lu\n", GetLastError());
    ok(!wglGetCurrentContext() && !wglGetCurrentDC(), "queda un contexto actual\n");
    Thread = OtherThread(DcA, Context);
    ok(Thread.Result, "suelto, otro hilo no puede: error %lu\n", Thread.Error);

    /* A cached DC is the same handle on another window */
    C = Window(420, 20, 150, 90, WS_VISIBLE, "glctxc");
    D = Window(420, 130, 110, 140, WS_VISIBLE, "glctxc");
    DcC = GetDCEx(C, 0, DCX_CACHE);
    SetFormat(DcC, Number);
    ok(wglMakeCurrent(DcC, Context), "en C: error %lu\n", GetLastError());
    Paint(DcC, RED);
    ok(Center(C) == RED, "C: color %#lx\n", Center(C));
    Old = DcC;
    ReleaseDC(C, DcC);
    DcD = GetDCEx(D, 0, DCX_CACHE);
    if (DcD != Old) printf("aviso: el DC no se repite (%p y %p)\n", Old, DcD);
    SetFormat(DcD, Number);
    ok(wglMakeCurrent(DcD, Context), "en D: error %lu\n", GetLastError());
    glViewport(0, 0, 110, 140);
    Paint(DcD, BLUE);
    ok(Center(D) == BLUE, "D: color %#lx\n", Center(D));
    ok(Center(C) == RED, "C cambia al pintar en D: color %#lx\n", Center(C));

    /* The window grows with the context on it */
    SetWindowPos(D, NULL, 0, 0, 300, 200, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Paint(DcD, GREEN);
    Paint(DcD, GREEN);
    ok(Center(D) == GREEN, "D agrandada: color %#lx\n", Center(D));

    /* Every refusal leaves the previous one in place */
    if ((Second = Format(DcA, Software, 1)))
    {
        HWND E = Window(20, 300, 100, 80, WS_VISIBLE, "glctx");
        HDC DcE = GetDC(E);

        SetFormat(DcE, Second);
        ok(!wglMakeCurrent(DcE, Context), "acepta una ventana de otro formato\n");
        ok(wglGetCurrentContext() == Context && wglGetCurrentDC() == DcD, "pierde el contexto actual\n");
        Paint(DcD, RED);
        ok(Center(D) == RED, "D tras el rechazo: color %#lx\n", Center(D));

        /* The lists are shared between formats of the same driver */
        Other = wglCreateContext(DcE);
        ok(Other != NULL, "contexto de otro formato: error %lu\n", GetLastError());
        if (!Software)
        {
            GLuint List;

            ok(wglMakeCurrent(NULL, NULL), "soltar: error %lu\n", GetLastError());
            ok(wglShareLists(Context, Other), "wglShareLists: error %lu\n", GetLastError());
            wglMakeCurrent(DcD, Context);
            List = glGenLists(1);
            glNewList(List, GL_COMPILE);
            glEndList();
            wglMakeCurrent(DcE, Other);
            ok(glIsList(List), "la lista no se comparte\n");
        }
        wglMakeCurrent(DcD, Context);
        ok(wglDeleteContext(Other), "wglDeleteContext: error %lu\n", GetLastError());
        ReleaseDC(E, DcE);
        DestroyWindow(E);
    }

    /* Draw on a window and read from another */
    MakeRead = (void *)wglGetProcAddress("wglMakeContextCurrentARB");
    if (MakeRead)
    {
        ok(wglMakeCurrent(DcA, Context), "en A: error %lu\n", GetLastError());
        glClearColor(1, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ok(MakeRead(DcB, DcA, Context), "wglMakeContextCurrentARB: error %lu\n", GetLastError());
        ok(wglGetCurrentDC() == DcB, "el DC actual no es el de dibujo\n");
        glClearColor(0, 0, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ZeroMemory(Pixel, sizeof(Pixel));
        glReadPixels(5, 5, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, Pixel);
        ok(Pixel[0] == 255 && !Pixel[2], "no se lee de A: %u,%u,%u\n", Pixel[0], Pixel[1], Pixel[2]);
        ok(SwapBuffers(DcB), "SwapBuffers: error %lu\n", GetLastError());
        ok(Center(B) == BLUE, "B: color %#lx\n", Center(B));

        /* From nothing: the functions of OpenGL have to reach the driver */
        wglMakeCurrent(NULL, NULL);
        ok(MakeRead(DcA, DcA, Context), "sin contexto previo: error %lu\n", GetLastError());
        ok(wglGetCurrentContext() == Context, "el contexto actual no es el pedido\n");
        Paint(DcA, GREEN);
        ok(Center(A) == GREEN, "A: color %#lx\n", Center(A));
        Thread = OtherThread(DcB, Context);
        ok(!Thread.Result && Thread.Error == ERROR_BUSY, "otro hilo lo toma: %d, error %lu\n", Thread.Result, Thread.Error);
        ok(MakeRead(NULL, NULL, NULL), "soltar: error %lu\n", GetLastError());
        ok(!wglGetCurrentContext(), "queda un contexto actual\n");
        wglMakeCurrent(DcA, Context);
    }
    else if (!Software) printf("aviso: sin wglMakeContextCurrentARB\n");

    /* The layers */
    ok(wglMakeCurrent(DcA, Context), "en A: error %lu\n", GetLastError());
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ok(wglSwapLayerBuffers(DcA, WGL_SWAP_MAIN_PLANE), "wglSwapLayerBuffers: error %lu\n", GetLastError());
    ok(Center(A) == BLUE, "A por capas: color %#lx\n", Center(A));

    wglMakeCurrent(NULL, NULL);
    ok(wglDeleteContext(Context), "wglDeleteContext: error %lu\n", GetLastError());
    ReleaseDC(D, DcD);
    DestroyWindow(C);
    DestroyWindow(D);
Done:
    ReleaseDC(A, DcA);
    ReleaseDC(B, DcB);
    DestroyWindow(A);
    DestroyWindow(B);
}

/* A program may call OpenGL before and after having a context */
static DWORD WINAPI NoContext(void *Param)
{
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glFlush();
    ok(!glGetString(GL_VERSION), "hay version sin contexto\n");
    ok(glGetError() == GL_INVALID_OPERATION, "glGetError sin contexto\n");
    return 0;
}

int main(void)
{
    WNDCLASSA Class = {0};

    setvbuf(stdout, NULL, _IONBF, 0);
    Class.lpfnWndProc = DefWindowProcA;
    Class.hInstance = GetModuleHandleA(NULL);
    Class.hbrBackground = CreateSolidBrush(RGB(64, 64, 64));
    Class.lpszClassName = "glctxc";
    RegisterClassA(&Class);
    Class.style = CS_OWNDC;
    Class.lpszClassName = "glctx";
    RegisterClassA(&Class);
    Test(FALSE);
    Test(TRUE);
    printf("contextos de OpenGL: %d pruebas, %d fallos\n", Tests, Failures);
    Kind = "sin contexto";
    NoContext(NULL);
    WaitForSingleObject(CreateThread(NULL, 0, NoContext, NULL, 0, NULL), 10000);
    printf("con las llamadas sin contexto: %d pruebas, %d fallos\n", Tests, Failures);
    fflush(stdout);
    return Failures != 0;
}
