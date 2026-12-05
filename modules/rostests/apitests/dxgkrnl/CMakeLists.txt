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

# Nucleo NT6.1 reducido: pruebas CPU sin USER32, dxgkrnl ni D3D.
add_library(nt61scene STATIC
    ${REACTOS_SOURCE_DIR}/win32ss/dwm/nt61/nt61scene.cpp
    ${REACTOS_SOURCE_DIR}/win32ss/dwm/nt61/nt61engine.cpp)
target_include_directories(nt61scene PUBLIC
    ${REACTOS_SOURCE_DIR}/win32ss/dwm/nt61
    ${REACTOS_SOURCE_DIR}/sdk/include/c++)

add_executable(nt61scene_apitest Nt61Scene.cpp)
target_link_libraries(nt61scene_apitest nt61scene cpprt)
set_module_type(nt61scene_apitest win32cui)
add_importlibs(nt61scene_apitest msvcrt kernel32)
add_rostests_file(TARGET nt61scene_apitest)

add_executable(nt61engine_apitest Nt61Engine.cpp)
target_link_libraries(nt61engine_apitest nt61scene cpprt)
set_module_type(nt61engine_apitest win32cui)
add_importlibs(nt61engine_apitest msvcrt kernel32)
add_rostests_file(TARGET nt61engine_apitest)

# Fase 2: adaptador real a secciones por HWND, separado del prototipo anterior.
add_executable(nt61dwmtest
    dwmtest.c
    ${REACTOS_SOURCE_DIR}/win32ss/dwm/milcore/core/compositor/nt61compositor.c)
target_link_libraries(nt61dwmtest nt61scene cpprt)
set_module_type(nt61dwmtest win32cui)
add_importlibs(nt61dwmtest msvcrt kernel32 user32)
add_rostests_file(TARGET nt61dwmtest)
