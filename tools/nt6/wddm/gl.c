/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     OpenGL: legacy and core contexts, shaders, two threads and present
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o gl64.exe gl.c -lopengl32 -lgdi32 -luser32
 */

#include <windows.h>
#include <stdio.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

#define SIZE 128

#define FUNCTIONS(F) \
    F(PFNGLCREATESHADERPROC, glCreateShader) F(PFNGLSHADERSOURCEPROC, glShaderSource) \
    F(PFNGLCOMPILESHADERPROC, glCompileShader) F(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    F(PFNGLCREATEPROGRAMPROC, glCreateProgram) F(PFNGLATTACHSHADERPROC, glAttachShader) \
    F(PFNGLLINKPROGRAMPROC, glLinkProgram) F(PFNGLGETPROGRAMIVPROC, glGetProgramiv) \
    F(PFNGLUSEPROGRAMPROC, glUseProgram) F(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) \
    F(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) F(PFNGLGENBUFFERSPROC, glGenBuffers) \
    F(PFNGLBINDBUFFERPROC, glBindBuffer) F(PFNGLBUFFERDATAPROC, glBufferData) \
    F(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    F(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray)

#define DECLARE(Type, Name) static Type p_##Name;
FUNCTIONS(DECLARE)

static LRESULT CALLBACK WindowProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    return DefWindowProcA(Window, Message, WParam, LParam);
}

static HWND NewWindow(int X)
{
    HWND Window = CreateWindowA("nt6gl", "gl", WS_POPUP | WS_VISIBLE, X, 40, SIZE, SIZE, NULL, NULL, NULL, NULL);
    MSG Message;

    SetWindowPos(Window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    while (PeekMessageA(&Message, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&Message);
    return Window;
}

static BOOL SetFormat(HDC Dc)
{
    PIXELFORMATDESCRIPTOR Format = { sizeof(Format), 1 };
    int Index;

    Format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    Format.iPixelType = PFD_TYPE_RGBA;
    Format.cColorBits = 32;
    Format.cDepthBits = 24;
    Index = ChoosePixelFormat(Dc, &Format);
    ok(Index > 0, "ChoosePixelFormat error %lu\n", GetLastError());
    ok(DescribePixelFormat(Dc, Index, sizeof(Format), &Format) > 0, "DescribePixelFormat\n");
    ok(!(Format.dwFlags & PFD_GENERIC_FORMAT), "el formato %d es del OpenGL generico\n", Index);
    return SetPixelFormat(Dc, Index, &Format);
}

static DWORD ReadBack(int X, int Y)
{
    BYTE Pixel[4] = { 0 };

    glReadPixels(X, Y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, Pixel);
    return RGB(Pixel[0], Pixel[1], Pixel[2]);
}

/* What ends up on the screen, not in the window */
static void CheckScreen(HWND Window, int X, int Y, COLORREF Expected, int Line)
{
    HDC Screen = GetDC(NULL);
    POINT Point = { X, Y };
    COLORREF Color = CLR_INVALID;
    int i;

    ClientToScreen(Window, &Point);
    for (i = 0; i < 40 && Color != Expected; i++)
    {
        if (i) Sleep(25);
        Color = GetPixel(Screen, Point.x, Point.y);
    }
    ReleaseDC(NULL, Screen);
    ok(Color == Expected, "(linea %d) pantalla %d,%d = %06lx, no %06lx\n", Line, X, Y, Color, Expected);
}

static DWORD WINAPI Thread(void *Parameter)
{
    int Number = (int)(INT_PTR)Parameter, i, Bad = 0;
    HWND Window = NewWindow(200 + Number * 140);
    HDC Dc = GetDC(Window);
    HGLRC Context;

    if (!SetFormat(Dc) || !(Context = wglCreateContext(Dc)) || !wglMakeCurrent(Dc, Context))
        return 1000;
    for (i = 0; i < 100; i++)
    {
        BYTE Shade = (BYTE)(i * 2 + Number);

        glClearColor(Shade / 255.0f, Number / 255.0f, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        if (ReadBack(5, 5) != RGB(Shade, Number, 0)) Bad++;
        SwapBuffers(Dc);
    }
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(Context);
    ReleaseDC(Window, Dc);
    DestroyWindow(Window);
    return Bad;
}

static GLuint Shader(GLenum Type, const char *Source)
{
    GLuint Name = p_glCreateShader(Type);
    GLint Status = 0;

    p_glShaderSource(Name, 1, &Source, NULL);
    p_glCompileShader(Name);
    p_glGetShaderiv(Name, GL_COMPILE_STATUS, &Status);
    ok(Status, "el sombreador %x no compila\n", Type);
    return Name;
}

static void Core(HWND Window, HDC Dc, HGLRC Legacy)
{
    static const int Attributes[] =
    {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0
    };
    static const float Vertices[] = { -1, -1, 0, -1, -1, 1, 0, 1 };
    PFNWGLCREATECONTEXTATTRIBSARBPROC Create = (void *)wglGetProcAddress("wglCreateContextAttribsARB");
    GLuint Program, Array, Buffer;
    GLint Status = 0;
    HGLRC Context;
    PFNWGLSWAPINTERVALEXTPROC SwapInterval;
    DWORD Start;
    int Frames, Interval;

    ok(Create != NULL, "falta wglCreateContextAttribsARB\n");
    if (!Create) return;
    Context = Create(Dc, NULL, Attributes);
    ok(Context != NULL, "contexto 3.3: error %lx\n", GetLastError());
    if (!Context) return;
    ok(wglMakeCurrent(Dc, Context), "wglMakeCurrent\n");
    printf("  3.3: %s\n", (const char *)glGetString(GL_VERSION));

#define LOAD(Type, Name) p_##Name = (Type)(void *)wglGetProcAddress(#Name); ok(p_##Name != NULL, "falta " #Name "\n");
    FUNCTIONS(LOAD)

    Program = p_glCreateProgram();
    p_glAttachShader(Program, Shader(GL_VERTEX_SHADER,
        "#version 330 core\nlayout(location = 0) in vec2 p; void main() { gl_Position = vec4(p, 0, 1); }\n"));
    p_glAttachShader(Program, Shader(GL_FRAGMENT_SHADER,
        "#version 330 core\nout vec4 c; void main() { c = vec4(0, 1, 0, 1); }\n"));
    p_glLinkProgram(Program);
    p_glGetProgramiv(Program, GL_LINK_STATUS, &Status);
    ok(Status, "el programa no enlaza\n");
    p_glUseProgram(Program);
    p_glGenVertexArrays(1, &Array);
    p_glBindVertexArray(Array);
    p_glGenBuffers(1, &Buffer);
    p_glBindBuffer(GL_ARRAY_BUFFER, Buffer);
    p_glBufferData(GL_ARRAY_BUFFER, sizeof(Vertices), Vertices, GL_STATIC_DRAW);
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    p_glEnableVertexAttribArray(0);

    glViewport(0, 0, SIZE, SIZE);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    ok(ReadBack(10, 60) == RGB(0, 255, 0), "izquierda %06lx\n", ReadBack(10, 60));
    ok(ReadBack(100, 60) == RGB(0, 0, 255), "derecha %06lx\n", ReadBack(100, 60));
    ok(glGetError() == GL_NO_ERROR, "glGetError\n");
    ok(SwapBuffers(Dc), "SwapBuffers error %lu\n", GetLastError());
    CheckScreen(Window, 10, 60, RGB(0, 255, 0), __LINE__);
    CheckScreen(Window, 100, 60, RGB(0, 0, 255), __LINE__);

    SwapInterval = (void *)wglGetProcAddress("wglSwapIntervalEXT");
    ok(SwapInterval != NULL, "falta wglSwapIntervalEXT\n");
    for (Interval = 1; Interval >= 0 && SwapInterval; Interval--)
    {
        ok(SwapInterval(Interval), "wglSwapIntervalEXT(%d)\n", Interval);
        Start = GetTickCount();
        for (Frames = 0; GetTickCount() - Start < 1000; Frames++)
        {
            glClear(GL_COLOR_BUFFER_BIT);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            SwapBuffers(Dc);
        }
        printf("  %d cuadros por segundo, %s sincronia vertical\n", Frames, Interval ? "con" : "sin");
    }
    ok(wglMakeCurrent(Dc, Legacy), "volver al contexto anterior\n");
    ok(wglDeleteContext(Context), "wglDeleteContext\n");
}

int main(void)
{
    WNDCLASSA Class = { CS_OWNDC, WindowProc, 0, 0, NULL, NULL, NULL, NULL, NULL, "nt6gl" };
    HANDLE Threads[2];
    HWND Window;
    HGLRC Context;
    DWORD Bad;
    HDC Dc;
    int i;

    RegisterClassA(&Class);
    Window = NewWindow(40);
    Dc = GetDC(Window);
    ok(SetFormat(Dc), "SetPixelFormat error %lu\n", GetLastError());
    Context = wglCreateContext(Dc);
    ok(Context != NULL, "wglCreateContext error %lu\n", GetLastError());
    if (!Context) goto Done;
    ok(wglMakeCurrent(Dc, Context), "wglMakeCurrent error %lu\n", GetLastError());
    printf("  %s\n  %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));

    glViewport(0, 0, SIZE, SIZE);
    glClearColor(1, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glColor3f(1, 1, 0);
    glBegin(GL_QUADS);
    glVertex2f(-1, 0); glVertex2f(1, 0); glVertex2f(1, 1); glVertex2f(-1, 1);
    glEnd();
    ok(ReadBack(60, 100) == RGB(255, 255, 0), "arriba %06lx\n", ReadBack(60, 100));
    ok(ReadBack(60, 20) == RGB(255, 0, 0), "abajo %06lx\n", ReadBack(60, 20));
    ok(SwapBuffers(Dc), "SwapBuffers error %lu\n", GetLastError());
    CheckScreen(Window, 60, 20, RGB(255, 255, 0), __LINE__);
    CheckScreen(Window, 60, 100, RGB(255, 0, 0), __LINE__);

    Core(Window, Dc, Context);

    for (i = 0; i < 2; i++)
        Threads[i] = CreateThread(NULL, 0, Thread, (void *)(INT_PTR)(i + 1), 0, NULL);
    for (i = 0; i < 2; i++)
    {
        ok(WaitForSingleObject(Threads[i], 60000) == WAIT_OBJECT_0, "el hilo %d no termina\n", i);
        ok(GetExitCodeThread(Threads[i], &Bad) && !Bad, "hilo %d: %lu cuadros mal\n", i, Bad);
    }

    ok(wglMakeCurrent(NULL, NULL), "soltar el contexto\n");
    ok(wglDeleteContext(Context), "wglDeleteContext\n");
Done:
    printf("gl: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
