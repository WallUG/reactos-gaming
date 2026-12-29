
# The win32k half of the WoW64 layer. The table of the 32-bit win32k system
# calls follows w32ksvc32.h, the order in which the i386 user32/gdi32/win32u
# of this tree number them; each entry calls the thunk of its service when
# user.c or gdi.c has one (wow64_<service>), and otherwise one that says so
# and fails. As LiberNT (dll/win32/wow64win/CMakeLists.txt), the table is
# made here from w32ksvc32.h and the thunks found in the sources.

spec2def(wow64win.dll wow64win.spec ADD_IMPORTLIB)

# generated.c: the thunks tools/nt6/gen_wow64win.py writes for the services
# whose arguments only need widening
set(_wow64win_thunk_sources gdi.c generated.c user.c)
if(NT6_WDDM_LIBERNT)
    list(APPEND _wow64win_thunk_sources wddm/d3dkmt.c wddm/d3dkmt_wine.c)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${REACTOS_SOURCE_DIR}/win32ss/w32ksvcwddm.h
        ${CMAKE_CURRENT_SOURCE_DIR}/wddm/d3dkmt.c
        ${CMAKE_CURRENT_SOURCE_DIR}/wddm/d3dkmt_wine.c)
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${REACTOS_SOURCE_DIR}/win32ss/w32ksvc32.h
    ${CMAKE_CURRENT_SOURCE_DIR}/gdi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/generated.c
    ${CMAKE_CURRENT_SOURCE_DIR}/user.c)

set(_wow64win_thunks)
foreach(_source ${_wow64win_thunk_sources})
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/${_source} _lines REGEX "^NTSTATUS WINAPI wow64_Nt(User|Gdi|Dxgk)[A-Za-z0-9_]+\\(")
    foreach(_line ${_lines})
        string(REGEX MATCH "wow64_(Nt[A-Za-z0-9_]+)" _match "${_line}")
        list(APPEND _wow64win_thunks ${CMAKE_MATCH_1})
    endforeach()
endforeach()

# w32ksvc32.h as the i386 build reads it: without its _WIN64 entries
set(_wow64win_table "/* Generated from win32ss/w32ksvc32.h by dll/win32/wow64win/CMakeLists.txt. */\n\n")
set(_wow64win_skip FALSE)
set(_wow64win_count 0)
file(STRINGS ${REACTOS_SOURCE_DIR}/win32ss/w32ksvc32.h _lines)
if(NT6_WDDM_LIBERNT)
    file(STRINGS ${REACTOS_SOURCE_DIR}/win32ss/w32ksvcwddm.h _wddm_lines)
    list(APPEND _lines ${_wddm_lines})
endif()
foreach(_line ${_lines})
    string(STRIP "${_line}" _line)
    if(_line STREQUAL "#ifdef _WIN64")
        set(_wow64win_skip TRUE)
    elseif(_line MATCHES "^#endif.*_WIN64")
        set(_wow64win_skip FALSE)
    elseif(_line STREQUAL "#if DBG")
        string(APPEND _wow64win_table "#if DBG\n")
    elseif(_line MATCHES "^#endif.*DBG")
        string(APPEND _wow64win_table "#endif\n")
    elseif(NOT _wow64win_skip AND _line MATCHES "^SVC_\\(([A-Za-z0-9_]+),[ \t]*([0-9]+)\\)")
        set(_name Nt${CMAKE_MATCH_1})
        list(FIND _wow64win_thunks ${_name} _index)
        if(_index EQUAL -1)
            string(APPEND _wow64win_table "WOW64WIN_UNTHUNKED(${_name}, ${CMAKE_MATCH_2})\n")
        else()
            string(APPEND _wow64win_table "WOW64WIN_THUNK(${_name}, ${CMAKE_MATCH_2})\n")
            math(EXPR _wow64win_count "${_wow64win_count} + 1")
        endif()
    endif()
endforeach()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/w32ksyscalls.h "${_wow64win_table}")
message(STATUS "WoW64 win32k thunks: ${_wow64win_count}")

add_library(wow64win MODULE
    callback.c
    gdi.c
    generated.c
    syscall.c
    user.c
    ${CMAKE_CURRENT_BINARY_DIR}/wow64win.def)

set_module_type(wow64win win32dll ENTRYPOINT DllMain 12)
target_include_directories(wow64win PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}
    ${REACTOS_SOURCE_DIR}/win32ss/include)
# The native services are those of win32u.dll; the callbacks go through wow64.dll
add_importlibs(wow64win win32u wow64 ntdll)
add_dependencies(wow64win psdk)
if(NT6_WDDM_LIBERNT)
    add_subdirectory(wddm)
    target_link_libraries(wow64win wow64win_wddm)
endif()
add_cd_file(TARGET wow64win DESTINATION reactos/system32 FOR all)
