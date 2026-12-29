# With -DNT6_USB_TRACE=ON the USB and HID drivers keep their DPRINT1 in release
# builds, to see on a real machine (/DEBUGPORT=SCREEN) why a device does not
# start.
if(NT6_USB_TRACE AND NOT DBG)
    add_definitions(-DDPRINT1_IN_RELEASE)
endif()

if(NT6_HID_LIBERNT)
    add_subdirectory(libernt)
else()
    add_subdirectory(hidclass)
    add_subdirectory(hidparse)
    add_subdirectory(hidusb)
    add_subdirectory(kbdhid)
    add_subdirectory(mouhid)
endif()
