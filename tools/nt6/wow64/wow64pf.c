/* Native and WoW64 checks of NtGdiDescribePixelFormat. PIXELFORMATDESCRIPTOR
   is flat, so the thunk only widens the arguments; the results must match the
   native mode exactly, including the case where the display driver reports no
   pixel formats. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef INT (WINAPI *DESCRIBE_PF)(HDC, INT, UINT, PPIXELFORMATDESCRIPTOR);

static int failures;

static void check(int ok, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    printf(ok ? "ok   " : "FAIL ");
    vprintf(format, args);
    printf("\n");
    va_end(args);
    if (!ok) failures++;
}

int main(void)
{
    HMODULE win32u, gdi32;
    DESCRIBE_PF nt_fn, gdi_fn;
    HDC screen;
    INT max_nt, max_gdi, ret_nt, ret_gdi;
    PIXELFORMATDESCRIPTOR pfd_nt, pfd_gdi;

    printf("wow64pf: start (sizeof(void*)=%u, sizeof(PFD)=%u)\n",
           (unsigned)sizeof(void *), (unsigned)sizeof(PIXELFORMATDESCRIPTOR));
    check(sizeof(PIXELFORMATDESCRIPTOR) == 40, "PIXELFORMATDESCRIPTOR is 40 bytes");

    win32u = LoadLibraryW(L"win32u.dll");
    check(win32u != NULL, "LoadLibrary win32u");
    gdi32 = GetModuleHandleW(L"gdi32.dll");
    check(gdi32 != NULL, "gdi32 loaded");
    if (!win32u || !gdi32) goto Done;

    nt_fn = (void *)GetProcAddress(win32u, "NtGdiDescribePixelFormat");
    gdi_fn = (void *)GetProcAddress(gdi32, "GdiDescribePixelFormat");
    check(nt_fn != NULL, "NtGdiDescribePixelFormat export");
    check(gdi_fn != NULL, "GdiDescribePixelFormat gdi32 export");
    if (!nt_fn || !gdi_fn) goto Done;

    screen = GetDC(NULL);
    check(screen != NULL, "GetDC(NULL)");
    if (!screen) goto Done;

    /* Query the maximum format index: ppfd NULL with cjpfd 0. */
    max_nt = nt_fn(screen, 1, 0, NULL);
    max_gdi = gdi_fn(screen, 1, 0, NULL);
    check(max_nt == max_gdi, "max format via win32u %d == gdi32 %d", max_nt, max_gdi);
    check(max_nt >= 0, "max format is not an error %d", max_nt);

    /* Invalid HDC must fail in both paths. */
    check(nt_fn((HDC)0x12345, 1, 0, NULL) == 0, "invalid HDC returns 0");
    check(gdi_fn((HDC)0x12345, 1, 0, NULL) == 0, "invalid HDC gdi32 returns 0");

    if (max_nt > 0)
    {
        memset(&pfd_nt, 0, sizeof(pfd_nt));
        memset(&pfd_gdi, 0, sizeof(pfd_gdi));
        ret_nt = nt_fn(screen, 1, sizeof(pfd_nt), &pfd_nt);
        ret_gdi = gdi_fn(screen, 1, sizeof(pfd_gdi), &pfd_gdi);
        check(ret_nt != 0 && ret_nt == ret_gdi, "format 1 via win32u %d == gdi32 %d",
              ret_nt, ret_gdi);
        check(pfd_nt.nSize == sizeof(PIXELFORMATDESCRIPTOR) && pfd_nt.cColorBits > 0,
              "format 1 nSize %u cColorBits %u dwFlags %lx",
              pfd_nt.nSize, pfd_nt.cColorBits, pfd_nt.dwFlags);
        check(memcmp(&pfd_nt, &pfd_gdi, sizeof(pfd_nt)) == 0,
              "win32u and gdi32 descriptors are identical");
        check(nt_fn(screen, max_nt, sizeof(pfd_nt), &pfd_nt) != 0,
              "format %d (last) is valid", max_nt);
        check(nt_fn(screen, max_nt + 1, sizeof(pfd_nt), &pfd_nt) == 0,
              "format %d (past last) returns 0", max_nt + 1);
        check(nt_fn(screen, 0, sizeof(pfd_nt), &pfd_nt) == 0,
              "format 0 returns 0");
    }
    else
    {
        printf("info display driver reports no pixel formats (max=0); "
               "only the shared zero result is validated\n");
        check(nt_fn(screen, 1, sizeof(pfd_nt), &pfd_nt) == 0,
              "format 1 with no formats returns 0");
    }

    /* ppfd NULL with a nonzero size is rejected natively. */
    check(nt_fn(screen, 1, sizeof(pfd_nt), NULL) == 0,
          "NULL ppfd with cjpfd!=0 returns 0");

    ReleaseDC(NULL, screen);

Done:
    if (win32u) FreeLibrary(win32u);
    printf("wow64pf: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
