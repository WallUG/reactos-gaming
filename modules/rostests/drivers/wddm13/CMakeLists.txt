# Test miniport: the software engine of BasicDisplay behind the paging contract
# of a WDDM 1.3 GPU with physical addressing. Only with -DNT6_WDDM13_TEST=ON.
if(NT6_WDDM_LIBERNT AND NT6_WDDM13_TEST)
    use_wddm_headers()

    set(REACTOS_WDDM_TARGET_LEVEL 1300)
    set(REACTOS_WDDM_TARGET_INTERFACE_VERSION 0x4002)
    include(${REACTOS_SOURCE_DIR}/sdk/lib/drivers/softgpu/softgpu.cmake)
    add_softgpu_engine(wddm13_engine DEFINITIONS DxgkInitialize=Wddm13Initialize)

    spec2def(wddm13.sys ${SOFTGPU_ENGINE_SPEC})
    add_library(wddm13 MODULE wddm13.c ${CMAKE_CURRENT_BINARY_DIR}/wddm13.def)
    set_module_type(wddm13 kernelmodedriver)
    target_link_libraries(wddm13 wddm13_engine)
    add_importlibs(wddm13 ntoskrnl hal)
    add_dependencies(wddm13 bugcodes xdk)
    add_cd_file(TARGET wddm13 DESTINATION reactos/system32/drivers FOR all)
    add_registry_inf(wddm13_reg.inf)
endif()
