list(APPEND SOURCE
    D3dkmtOpenAdapter.c
    DxgkrnlAlloc.c
    DxgkrnlCompositor.c
    DxgkrnlOwnership.c
    DxgkrnlPresentSurface.c
    DxgkrnlSched.c
    DxgkrnlSync.c
    DxgkrnlVidPn.c
    StartDxgKrnl.c
    StartWddmDod.c
    WddmNvAdapter.c
    testlist.c)

add_executable(dxgkrnl_apitest
    ${SOURCE})

# The compositor of milcore: the test runs it in a child process (the role
# that the DWM has in the real world: another process). The module is built
# here because the apitests are configured before the DWM tree.
add_library(dxgkrnlCompositor STATIC
    ${REACTOS_SOURCE_DIR}/win32ss/dwm/milcore/core/compositor/dwmcompositor.c)
add_dependencies(dxgkrnlCompositor psdk)
include_directories(${REACTOS_SOURCE_DIR}/win32ss/dwm/milcore/core/compositor)

target_link_libraries(dxgkrnl_apitest wine ${PSEH_LIB} dxgkrnlCompositor)
set_module_type(dxgkrnl_apitest win32cui)
add_importlibs(dxgkrnl_apitest advapi32 msvcrt kernel32 ntdll user32 gdi32)
add_rostests_file(TARGET dxgkrnl_apitest)

# Compositor minimo para validar DWM con el ICD NVIDIA.
add_executable(dwmtest
    dwmtest.c
    ${REACTOS_SOURCE_DIR}/win32ss/dwm/milcore/core/compositor/dwmcompositor.c)
set_module_type(dwmtest win32cui)
add_importlibs(dwmtest msvcrt kernel32 user32 gdi32)
add_rostests_file(TARGET dwmtest)

# Prueba entre procesos de las superficies compartidas reales de dwmapi.
add_executable(dwmsharetest dwmsharetest.c)
set_module_type(dwmsharetest win32cui)
add_dependencies(dwmsharetest dwmapi)
add_importlibs(dwmsharetest msvcrt kernel32 user32)
add_rostests_file(TARGET dwmsharetest)
