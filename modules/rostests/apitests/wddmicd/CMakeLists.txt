list(APPEND SOURCE
    testlist.c
    wddmicd.c)

add_executable(wddmicd_apitest
    ${SOURCE})

target_link_libraries(wddmicd_apitest wine ${PSEH_LIB} wddm_vulkan)
set_module_type(wddmicd_apitest win32cui)
add_importlibs(wddmicd_apitest msvcrt kernel32 ntdll)
add_rostests_file(TARGET wddmicd_apitest)

# The ICD that the test loads is the one that is built in the tree: it goes to
# the suppl directory of the test tree, so that the test does not depend on
# what is installed in the system.
add_rostests_file(TARGET wddm_icd SUBDIR suppl)
