
include_directories(${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/ffmpeg/compat)
include_directories(${REACTOS_SOURCE_DIR}/sdk/lib/3rdparty/ffmpeg)

list(APPEND SOURCE
    ffmpeg.c
    ffwrap.c
    wave.c
    testlist.c)

add_executable(nt6audio_apitest ${SOURCE})
target_link_libraries(nt6audio_apitest wine ${PSEH_LIB})
set_module_type(nt6audio_apitest win32cui)
add_importlibs(nt6audio_apitest winmm msvcrt kernel32 ntdll)
add_rostests_file(TARGET nt6audio_apitest)
