# Only the shader compiler of vkd3d, for Mesa. The sources are the ones of dll/directx/libernt/vkd3d.
cmake_minimum_required(VERSION 3.20)
project(vkd3d_shader_core C)
find_package(BISON REQUIRED)
find_package(FLEX REQUIRED)
set(V ${REACTOS_SOURCE}/dll/directx/libernt/vkd3d)
# The generated scanners include the Windows headers before vkd3d defines NONAMELESSUNION
add_definitions(-DNONAMELESSUNION= -D_USE_MATH_DEFINES -DLIBVKD3D_SHADER_SOURCE -DLIBVKD3D_SOURCE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00)
BISON_TARGET(hp ${V}/libs/vkd3d-shader/hlsl.y ${CMAKE_CURRENT_BINARY_DIR}/hlsl.tab.c)
FLEX_TARGET(hs ${V}/libs/vkd3d-shader/hlsl.l ${CMAKE_CURRENT_BINARY_DIR}/hlsl.yy.c)
ADD_FLEX_BISON_DEPENDENCY(hs hp)
BISON_TARGET(pp ${V}/libs/vkd3d-shader/preproc.y ${CMAKE_CURRENT_BINARY_DIR}/preproc.tab.c)
FLEX_TARGET(ps ${V}/libs/vkd3d-shader/preproc.l ${CMAKE_CURRENT_BINARY_DIR}/preproc.yy.c)
ADD_FLEX_BISON_DEPENDENCY(ps pp)
foreach(f vkd3d-common/blob vkd3d-common/debug vkd3d-common/error vkd3d-common/memory vkd3d-common/utf8
    vkd3d-shader/checksum vkd3d-shader/d3d_asm vkd3d-shader/d3dbc vkd3d-shader/dxbc vkd3d-shader/dxil vkd3d-shader/fx
    vkd3d-shader/glsl vkd3d-shader/hlsl vkd3d-shader/hlsl_codegen vkd3d-shader/hlsl_constant_ops vkd3d-shader/ir
    vkd3d-shader/msl vkd3d-shader/spirv vkd3d-shader/tpf vkd3d-shader/vkd3d_shader_main)
    list(APPEND SRC ${V}/libs/${f}.c)
endforeach()
add_library(vkd3d_shader_core STATIC ${SRC} ${BISON_hp_OUTPUTS} ${FLEX_hs_OUTPUTS} ${BISON_pp_OUTPUTS} ${FLEX_ps_OUTPUTS})
target_include_directories(vkd3d_shader_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/inc ${V} ${V}/include ${V}/include/private ${V}/libs/vkd3d-common ${V}/libs/vkd3d-shader ${CMAKE_CURRENT_BINARY_DIR})
target_compile_options(vkd3d_shader_core PRIVATE -ffunction-sections -fdata-sections -w)
