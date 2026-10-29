
list(APPEND SOURCE
    test.c
    testlist.c)

add_executable(pnp_apitest ${SOURCE})
set_module_type(pnp_apitest win32cui)
add_importlibs(pnp_apitest advapi32 setupapi msvcrt kernel32)
add_rostests_file(TARGET pnp_apitest)
