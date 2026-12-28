# PROJECT:     ReactOS Gaming (NT6)
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     Build the 32-bit half of WoW64 from the same source revision
#
# Adapted from LiberNT (sdk/cmake/wow64.cmake). CMake selects one compiler
# architecture per configured tree, so the i386 binaries come from a nested
# build tree configured for ARCH=i386 with WOW64_I386_RUNTIME. The targets to
# build there are listed in wow64_targets.cmake, which is checked below
# against the link closure of what it lists. A single wow64_i386 target drives
# one nested build of all of them; the files land in reactos/SysWOW64.

include("${REACTOS_SOURCE_DIR}/sdk/cmake/wow64_targets.cmake")

set(WOW64_I386_BINARY_DIR "${REACTOS_BINARY_DIR}/_wow64_i386")
set(WOW64_I386_TARGETS ${WOW64_I386_MODULES} ${WOW64_I386_AUXILIARY_MODULES} ${WOW64_I386_EXECUTABLES})

# Walk a target's link closure to find the DLL modules it imports. ReactOS
# links DLL imports through "lib<module>" import libraries, so those names
# are mapped back to the module targets that provide them. Delay-loaded
# imports ("lib<module>_delayed") count too: they are loaded on demand, but a
# missing one kills the process when it is first used (user32 delay-loads
# usp10 for the edit control).
set_property(GLOBAL PROPERTY WOW64_I386_VISITED_TARGETS)
set_property(GLOBAL PROPERTY WOW64_I386_LINKED_MODULES)

function(_wow64_collect_linked_modules _target)
    get_property(_visited GLOBAL PROPERTY WOW64_I386_VISITED_TARGETS)
    if(_target IN_LIST _visited)
        return()
    endif()
    set_property(GLOBAL APPEND PROPERTY WOW64_I386_VISITED_TARGETS "${_target}")

    get_target_property(_type "${_target}" TYPE)
    if(_type STREQUAL "MODULE_LIBRARY" OR _type STREQUAL "SHARED_LIBRARY")
        set_property(GLOBAL APPEND PROPERTY WOW64_I386_LINKED_MODULES "${_target}")
    endif()

    # Interface libraries only carry the INTERFACE_ properties
    if(_type STREQUAL "INTERFACE_LIBRARY")
        set(_properties INTERFACE_LINK_LIBRARIES)
    else()
        set(_properties LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    endif()

    foreach(_property IN LISTS _properties)
        get_target_property(_links "${_target}" "${_property}")
        if(NOT _links OR _links MATCHES "-NOTFOUND$")
            continue()
        endif()

        foreach(_link IN LISTS _links)
            string(REGEX REPLACE "^\\$<LINK_ONLY:([^>]+)>$" "\\1" _dependency "${_link}")
            if(TARGET "${_dependency}")
                _wow64_collect_linked_modules("${_dependency}")
            endif()

            if(_dependency MATCHES "^lib(.+)$")
                set(_module "${CMAKE_MATCH_1}")
                string(REGEX REPLACE "_delayed$" "" _module "${_module}")
                if(NOT TARGET "${_module}")
                    string(REPLACE "." "_" _module "${_module}")
                endif()
                if(TARGET "${_module}")
                    get_target_property(_dependency_type "${_module}" TYPE)
                    if(_dependency_type STREQUAL "MODULE_LIBRARY" OR _dependency_type STREQUAL "SHARED_LIBRARY")
                        _wow64_collect_linked_modules("${_module}")
                    endif()
                endif()
            endif()
        endforeach()
    endforeach()
endfunction()

foreach(_target IN LISTS WOW64_I386_TARGETS)
    if(NOT TARGET "${_target}")
        message(FATAL_ERROR "wow64_targets.cmake lists '${_target}', which is not a target in this tree")
    endif()
    _wow64_collect_linked_modules("${_target}")
endforeach()

# The manifest must cover the static link closure of everything it lists;
# fail with the exact names to add so the list cannot silently rot.
get_property(_wow64_linked_modules GLOBAL PROPERTY WOW64_I386_LINKED_MODULES)
set(_wow64_missing_modules)
foreach(_module IN LISTS _wow64_linked_modules)
    if(NOT _module IN_LIST WOW64_I386_TARGETS)
        list(APPEND _wow64_missing_modules "${_module}")
    endif()
endforeach()

if(_wow64_missing_modules)
    list(SORT _wow64_missing_modules)
    list(JOIN _wow64_missing_modules "\n    " _wow64_missing_text)
    message(FATAL_ERROR "WoW64 targets import DLLs that are not listed in "
        "sdk/cmake/wow64_targets.cmake. Add these modules to WOW64_I386_MODULES:\n"
        "    ${_wow64_missing_text}")
endif()

# The nested tree mirrors this one, so each i386 file lives at the same
# relative path its native counterpart occupies here.
function(_wow64_get_target_file _target _output)
    get_target_property(_binary_dir "${_target}" BINARY_DIR)
    get_target_property(_type "${_target}" TYPE)
    get_target_property(_output_name "${_target}" OUTPUT_NAME)
    get_target_property(_prefix "${_target}" PREFIX)
    get_target_property(_suffix "${_target}" SUFFIX)

    if(NOT _output_name OR _output_name MATCHES "-NOTFOUND$")
        set(_output_name "${_target}")
    endif()
    if(NOT _prefix OR _prefix MATCHES "-NOTFOUND$")
        if(_type STREQUAL "EXECUTABLE")
            set(_prefix "${CMAKE_EXECUTABLE_PREFIX}")
        else()
            set(_prefix "${CMAKE_SHARED_MODULE_PREFIX}")
        endif()
    endif()
    if(_suffix MATCHES "-NOTFOUND$")
        if(_type STREQUAL "EXECUTABLE")
            set(_suffix "${CMAKE_EXECUTABLE_SUFFIX}")
        else()
            set(_suffix "${CMAKE_SHARED_MODULE_SUFFIX}")
        endif()
    endif()

    file(RELATIVE_PATH _relative_dir "${REACTOS_BINARY_DIR}" "${_binary_dir}")
    set(${_output} "${WOW64_I386_BINARY_DIR}/${_relative_dir}/${_prefix}${_output_name}${_suffix}" PARENT_SCOPE)
endfunction()

set(WOW64_I386_FILES)
foreach(_target IN LISTS WOW64_I386_MODULES WOW64_I386_EXECUTABLES)
    _wow64_get_target_file("${_target}" _file)
    list(APPEND WOW64_I386_FILES "${_file}")
endforeach()

# These only go to their side-by-side assembly, as the native ones
set(_wow64_side_by_side_files)
foreach(_target msvcp80 msvcp90 msvcr80 msvcr90)
    _wow64_get_target_file("${_target}" _file)
    list(APPEND _wow64_side_by_side_files "${_file}")
endforeach()

# The i386 compiler of the same toolchain. With RosBE it sits next to the
# amd64 one (RosBE/amd64/bin and RosBE/i386/bin); it can also be given with
# WOW64_I386_TOOLCHAIN_DIR. The nested configure and build run with it first
# in PATH, so the toolchain file finds it instead of another i686 compiler.
get_filename_component(_wow64_compiler_dir "${CMAKE_C_COMPILER}" DIRECTORY)
find_program(WOW64_I386_C_COMPILER
    NAMES i686-w64-mingw32-gcc
    HINTS ${WOW64_I386_TOOLCHAIN_DIR} "${_wow64_compiler_dir}/../../i386/bin"
    NO_DEFAULT_PATH)
if(NOT WOW64_I386_C_COMPILER)
    find_program(WOW64_I386_C_COMPILER NAMES i686-w64-mingw32-gcc)
endif()
if(NOT WOW64_I386_C_COMPILER)
    message(FATAL_ERROR "WoW64: no i686-w64-mingw32-gcc found; set WOW64_I386_TOOLCHAIN_DIR")
endif()
get_filename_component(_wow64_i386_toolchain_dir "${WOW64_I386_C_COMPILER}" DIRECTORY)
set(_wow64_i386_env ${CMAKE_COMMAND} -E env "PATH=${_wow64_i386_toolchain_dir}:$ENV{PATH}")

# The nested tree is configured like this one, for i386. The options that
# change what the user-mode DLLs export or report are passed through, so both
# halves describe the same system.
get_filename_component(_wow64_toolchain "${CMAKE_TOOLCHAIN_FILE}" ABSOLUTE BASE_DIR "${REACTOS_SOURCE_DIR}")
set(_wow64_i386_cmake_args
    -DNT6_WDDM_LIBERNT=${NT6_WDDM_LIBERNT}
    -DNT6_HID_LIBERNT=${NT6_HID_LIBERNT}
    -DNT6_TASKMGR_LIBERNT=${NT6_TASKMGR_LIBERNT}
    -DARCH:STRING=i386
    -DENABLE_WOW64:BOOL=OFF
    -DWOW64_I386_RUNTIME:BOOL=ON
    -DCMAKE_BUILD_TYPE:STRING=${CMAKE_BUILD_TYPE}
    -DCMAKE_TOOLCHAIN_FILE:FILEPATH=${_wow64_toolchain}
    -DDBG:BOOL=${DBG}
    -DKDBG:BOOL=${KDBG}
    -D_WINKD_:BOOL=${_WINKD_}
    -DSEPARATE_DBG:BOOL=${SEPARATE_DBG}
    -DUSE_DUMMY_PSEH:BOOL=${USE_DUMMY_PSEH}
    -DDLL_EXPORT_VERSION:STRING=${DLL_EXPORT_VERSION}
    -DREACTOS_TARGET_NT:STRING=${REACTOS_TARGET_NT}
    -DNT6_PRODUCT_VERSION:BOOL=${NT6_PRODUCT_VERSION}
    -DENABLE_ROSTESTS:BOOL=${ENABLE_ROSTESTS}
    -DENABLE_CCACHE:BOOL=${ENABLE_CCACHE})

# Reconfigure the i386 tree only when its configuration inputs change. Once
# generated, the nested Ninja graph tracks the normal CMake/source dependencies.
string(JOIN "\n" _wow64_i386_configure_signature ${_wow64_i386_cmake_args} "C compiler: ${WOW64_I386_C_COMPILER}")
set(_wow64_i386_signature_file "${REACTOS_BINARY_DIR}/CMakeFiles/wow64-i386-configure.txt")
set(_wow64_i386_configure_stamp "${REACTOS_BINARY_DIR}/CMakeFiles/wow64-i386-configure.stamp")
file(GENERATE OUTPUT "${_wow64_i386_signature_file}" CONTENT "${_wow64_i386_configure_signature}\n")

add_custom_command(
    OUTPUT "${_wow64_i386_configure_stamp}"
    COMMAND ${_wow64_i386_env} ${CMAKE_COMMAND} -S "${REACTOS_SOURCE_DIR}" -B "${WOW64_I386_BINARY_DIR}" -G "${CMAKE_GENERATOR}" ${_wow64_i386_cmake_args}
    COMMAND ${CMAKE_COMMAND} -E touch "${_wow64_i386_configure_stamp}"
    BYPRODUCTS "${WOW64_I386_BINARY_DIR}/build.ninja"
    DEPENDS "${_wow64_i386_signature_file}"
    COMMENT "Configuring the i386 tree for the WoW64 targets"
    USES_TERMINAL
    VERBATIM)

add_custom_target(wow64_i386_configure DEPENDS "${_wow64_i386_configure_stamp}")

# Every i386 file comes out of one nested build, which also checks that each
# of them is a PE32 image for i386 before it goes into SysWOW64.
list(LENGTH WOW64_I386_TARGETS _wow64_i386_target_count)
set(_wow64_i386_validate_list "${REACTOS_BINARY_DIR}/CMakeFiles/wow64-i386-validate.txt")
string(REPLACE ";" "\n" _wow64_i386_validate_text "${WOW64_I386_FILES}")
file(WRITE "${_wow64_i386_validate_list}" "${_wow64_i386_validate_text}\n")

add_custom_target(wow64_i386 ALL
    COMMAND ${_wow64_i386_env} ${CMAKE_COMMAND} --build "${WOW64_I386_BINARY_DIR}" --target ${WOW64_I386_TARGETS}
    COMMAND ${CMAKE_COMMAND} "-DWOW64_VALIDATE_LIST=${_wow64_i386_validate_list}"
            -P "${REACTOS_SOURCE_DIR}/sdk/cmake/wow64-validate.cmake"
    BYPRODUCTS ${WOW64_I386_FILES}
    COMMENT "Building ${_wow64_i386_target_count} i386 WoW64 targets"
    USES_TERMINAL
    VERBATIM)
add_dependencies(wow64_i386 wow64_i386_configure)

list(REMOVE_ITEM WOW64_I386_FILES ${_wow64_side_by_side_files})
add_cd_file(TARGET wow64_i386 FILE ${WOW64_I386_FILES} DESTINATION reactos/SysWOW64 FOR all)

# The side-by-side assemblies that the manifests of 32-bit programs name
foreach(_assembly
        "comctl32|microsoft.windows.common-controls_6595b64144ccf1df_5.82.2600.2982"
        "comctl32|microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982"
        "gdiplus|microsoft.windows.gdiplus_6595b64144ccf1df_1.1.7601.23038"
        "gdiplus|microsoft.windows.gdiplus_6595b64144ccf1df_1.0.14393.0"
        "msvcr80,msvcp80|microsoft.vc80.crt_1fc8b3b9a1e18e3b_8.0.50727.9680"
        "msvcr90,msvcp90|microsoft.vc90.crt_1fc8b3b9a1e18e3b_9.0.30729.6161")
    string(REPLACE "|" ";" _assembly "${_assembly}")
    list(GET _assembly 0 _modules)
    list(GET _assembly 1 _assembly)
    string(REPLACE "," ";" _modules "${_modules}")
    list(GET _modules 0 _first)
    foreach(_module IN LISTS _modules)
        _wow64_get_target_file("${_module}" _file)
        add_cd_file(TARGET wow64_i386 FILE "${_file}" DESTINATION reactos/winsxs/x86_${_assembly}_none_deadbeef FOR all)
    endforeach()
    add_cd_file(FILE ${REACTOS_SOURCE_DIR}/dll/win32/${_first}/x86_${_assembly}_none_deadbeef.manifest
        DESTINATION reactos/winsxs/manifests FOR all)
endforeach()

message(STATUS "WoW64: building ${_wow64_i386_target_count} i386 targets into SysWOW64")
