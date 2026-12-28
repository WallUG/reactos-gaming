set(CMAKE_C_STANDARD 11)

remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x600)

list(APPEND SOURCE
dwmcompositor.c
    )

# The compositor is a module of its own: it does not need the engine of
# milcore (which needs d3dx9_36), so it can be used por el servicio del DWM
# and por las pruebas sin arrastrar el motor entero.
add_library(milcoreCompositor STATIC ${SOURCE})
add_dependencies(milcoreCompositor psdk)
