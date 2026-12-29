
include_directories(${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/ffmpeg/compat)
include_directories(${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/ffmpeg)

list(APPEND SOURCE
    audioclient.c
    ffmpeg.c
    ffwrap.c
    mmdevice.c
    wave.c
    testlist.c)

add_executable(nt6audio_apitest ${SOURCE})
target_link_libraries(nt6audio_apitest wine uuid ${PSEH_LIB})
set_module_type(nt6audio_apitest win32cui)
add_importlibs(nt6audio_apitest winmm ole32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET nt6audio_apitest)

if(NT6_FFMPEG_DIR)
    foreach(_dll avutil-60.dll avcodec-62.dll avformat-62.dll swscale-9.dll swresample-6.dll)
        add_cd_file(FILE ${NT6_FFMPEG_DIR}/${_dll} DESTINATION reactos/system32 FOR all)
    endforeach()
    add_cd_file(FILE ${NT6_FFMPEG_DIR}/COPYING.LGPLv2.1 DESTINATION reactos/system32 FOR all)
endif()
