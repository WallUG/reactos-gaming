list(APPEND SOURCE
    D3dkmtOpenAdapter.c
    DxgkrnlAlloc.c
    DxgkrnlPresentSurface.c
    DxgkrnlSched.c
    DxgkrnlSync.c
    DxgkrnlVidPn.c
    StartDxgKrnl.c
    StartWddmDod.c
    testlist.c)

add_executable(dxgkrnl_apitest
    ${SOURCE})

target_link_libraries(dxgkrnl_apitest wine ${PSEH_LIB})
set_module_type(dxgkrnl_apitest win32cui)
add_importlibs(dxgkrnl_apitest advapi32 msvcrt kernel32 ntdll user32)
add_rostests_file(TARGET dxgkrnl_apitest)
