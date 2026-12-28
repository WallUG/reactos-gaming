list(APPEND SOURCE
     close.c
     create.c
     dismount.c
     ea.c
     fastio.c
     fileinfo.c
     flush.c
     fsctrl.c
     ntblockio.c
     ntfsinit.c
     pagingfile.c
     pathname.c
     pnp.c
     read.c
     settings.c
     security.c
     txfnone.c
     fsrtlnt7.c
     usn.c
     vol.c
     volumelock.c
     write.c
)

set(EXPAND_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/expand)

add_library(ntfs MODULE ${SOURCE} ${EXPAND_SOURCE_DIR}/expandcore.c ntfs.rc)
set_module_type(ntfs kernelmodedriver)
target_include_directories(ntfs PRIVATE ${EXPAND_SOURCE_DIR})
set_source_files_properties(${EXPAND_SOURCE_DIR}/expandcore.c PROPERTIES
    COMPILE_DEFINITIONS EXPAND_VOLUME_ONLY
    SKIP_PRECOMPILE_HEADERS ON)
target_link_libraries(ntfs ntfslib_new ${PSEH_LIB} memcmp ntfslib_new_km)
if(GDB AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_compile_options(ntfs PRIVATE -O0)
endif()
add_importlibs(ntfs ntoskrnl hal)
add_pch(ntfs ntfspch.h SOURCE)
add_cd_file(TARGET ntfs DESTINATION reactos/system32/drivers NO_CAB FOR all)
