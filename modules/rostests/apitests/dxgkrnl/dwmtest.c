/*
 * Compositor minimo para validar DWM con el ICD NVIDIA.
 */
#include <windows.h>
#include <stdio.h>
#include "dwmcompositor.h"

int
main(void)
{
    MILCORE_COMPOSITOR_CONFIG Config;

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

    wprintf(L"dwmtest: compositor registrado, 1024x768x32\n");
    for (;;)
        Sleep(1000);

    return 0;
}
