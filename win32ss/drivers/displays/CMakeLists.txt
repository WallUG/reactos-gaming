
add_subdirectory(framebuf)
add_subdirectory(vga)

# WDDM RDDM display-only miniport: only in the builds with the Vista export
# set, like dxgkrnl itself.
if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600)
    add_subdirectory(wddm_dod)
endif()
