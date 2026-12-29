
include_directories(
    include
    ${REACTOS_SOURCE_DIR}/win32ss/include)

if(NT6_WDDM_LIBERNT)
    # The D3DKMT calls are those of gdi32
    set(_vista_spec ${CMAKE_CURRENT_SOURCE_DIR}/gdi32_vista.spec)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_vista_spec})
    file(READ ${_vista_spec} _vista_spec_text)
    string(REGEX REPLACE "(D3DKMT[A-Za-z0-9]+)(\\([^)]*\\))[^\n]*" "\\1\\2 gdi32.\\1" _vista_spec_text "${_vista_spec_text}")
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/gdi32_vista_nt10.spec CONTENT "${_vista_spec_text}")
    file(RELATIVE_PATH _vista_spec ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/gdi32_vista_nt10.spec)
    spec2def(gdi32_vista.dll ${_vista_spec} ADD_IMPORTLIB)
else()
    spec2def(gdi32_vista.dll gdi32_vista.spec ADD_IMPORTLIB)
endif()

list(APPEND SOURCE
    dc.c
    d3dkmt.c
    d3dkmtapi.c)

add_library(gdi32_vista MODULE
    ${SOURCE}
    gdi32_vista.rc
    ${CMAKE_CURRENT_BINARY_DIR}/gdi32_vista.def)

set_module_type(gdi32_vista win32dll UNICODE ENTRYPOINT 0)

if(NT6_WDDM_LIBERNT)
    # gdi32 exports the calls of wddm/ instead of those of d3dkmtapi.c
    add_subdirectory(wddm)
    add_library(gdi32_vista_static dc.c d3dkmt.c)
else()
    add_library(gdi32_vista_static ${SOURCE})
endif()
target_link_libraries(gdi32_vista_static win32ksys)
add_dependencies(gdi32_vista_static psdk)

target_link_libraries(gdi32_vista win32ksys)

add_importlibs(gdi32_vista user32 msvcrt kernel32 ntdll)
#add_pch(gdi32_vista include/precomp.h SOURCE)
add_dependencies(gdi32_vista psdk)
add_cd_file(TARGET gdi32_vista DESTINATION reactos/system32 FOR all)
