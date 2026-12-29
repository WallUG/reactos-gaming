
spec2def(redirtest.dll redirtest.spec ADD_IMPORTLIB)

list(APPEND SOURCE1
    redirtest1.c
    ${CMAKE_CURRENT_BINARY_DIR}/redirtest_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/redirtest.def)

list(APPEND SOURCE2
    redirtest2.c
    ${CMAKE_CURRENT_BINARY_DIR}/redirtest_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/redirtest.def)

add_library(redirtest1 MODULE ${SOURCE1})
set_module_type(redirtest1 win32dll IMAGEBASE default)
add_importlibs(redirtest1 msvcrt kernel32 ntdll)
# The name has to be the final one: the cabinet takes the name of the file,
# and the RENAME of add_rostests_file only applies to the loose files of the
# CD, so the installed system would get them with the wrong name.
set_target_properties(redirtest1 PROPERTIES OUTPUT_NAME "kernel32test_versioned")

add_rostests_file(TARGET redirtest1)

add_library(redirtest2 MODULE ${SOURCE2})
set_module_type(redirtest2 win32dll IMAGEBASE default)
add_importlibs(redirtest2 msvcrt kernel32 ntdll)
# Los dos DLL tienen el mismo nombre, asi que el segundo va a su propio
# directorio de salida.
set_target_properties(redirtest2 PROPERTIES OUTPUT_NAME "kernel32test_versioned"
                       LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/testdata)

add_rostests_file(TARGET redirtest2 SUBDIR testdata)
add_rostests_file(FILE "${CMAKE_CURRENT_SOURCE_DIR}/redirtest2.manifest" SUBDIR testdata)
add_rostests_file(FILE "${CMAKE_CURRENT_SOURCE_DIR}/redir2dep.manifest" SUBDIR testdata)
