
add_subdirectory(framebuf)
add_subdirectory(vga)

# GDI on the shadow primary of the dxgkrnl of LiberNT. With the other dxgkrnl
# this driver is part of win32k (gdi/eng/cdddisp.c).
if(NT6_WDDM_LIBERNT)
    add_subdirectory(cdd)
endif()

# WDDM RDDM display-only miniport: only in the builds with the Vista export
# set, like dxgkrnl itself.
if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600)
    add_subdirectory(wddm_dod)
endif()
