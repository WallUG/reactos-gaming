/*
 * Compositor minimo para validar DWM con el ICD NVIDIA.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "dwmcompositor.h"

int
main(
    _In_ int argc,
    _In_reads_(argc) char **argv)
{
    MILCORE_COMPOSITOR_CONFIG Config;
    BOOL EnableOn = FALSE;
    BOOL FailNext = FALSE;
    HANDLE Input;

    if (argc > 1 && !strcmp(argv[1], "--on"))
        EnableOn = TRUE;
    if (argc > 1 && !strcmp(argv[1], "--fail-next"))
    {
        EnableOn = TRUE;
        FailNext = TRUE;
    }

    ZeroMemory(&Config, sizeof(Config));
    Config.SectionName = L"DxgKrnlCompositorSurface";
    Config.Width = 1024;
    Config.Height = 768;
    Config.BytesPerPixel = 4;

    if (!MilCoreCompositor_Start(&Config))
    {
        wprintf(L"dwmtest: no se pudo iniciar el compositor (error %lu)\n",
                GetLastError());
        return 2;
    }

    wprintf(L"dwmtest: compositor registrado, 1024x768x32, estado OFF\n");
    if (EnableOn && !MilCoreCompositor_SetEnabled(TRUE))
        return 3;
    if (FailNext)
        MilCoreCompositor_FailNext();

    wprintf(L"dwmtest: teclas o=ON, f=OFF, x=fallo inducido\n");
    Input = GetStdHandle(STD_INPUT_HANDLE);
    for (;;)
    {
        DWORD Wait = WaitForSingleObject(Input, 1000);

        if (Wait == WAIT_OBJECT_0)
        {
            INPUT_RECORD Records[8];
            DWORD Count = 0;
            DWORD Index;

            if (!ReadConsoleInputA(Input, Records, 8, &Count))
                continue;
            for (Index = 0; Index < Count; Index++)
            {
                CHAR Key;

                if (Records[Index].EventType != KEY_EVENT ||
                    !Records[Index].Event.KeyEvent.bKeyDown)
                {
                    continue;
                }
                Key = Records[Index].Event.KeyEvent.uChar.AsciiChar;
                if (Key == 'o' || Key == 'O')
                    MilCoreCompositor_SetEnabled(TRUE);
                else if (Key == 'f' || Key == 'F')
                    MilCoreCompositor_SetEnabled(FALSE);
                else if (Key == 'x' || Key == 'X')
                    MilCoreCompositor_FailNext();
            }
        }
    }

    return 0;
}
