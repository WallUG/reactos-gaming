# With -DNT6_USB_TRACE=ON the USB and HID drivers keep their DPRINT1 in release
# builds, to see on a real machine (/DEBUGPORT=SCREEN) why a device does not
# start.
if(NT6_USB_TRACE AND NOT DBG)
    add_definitions(-DDPRINT1_IN_RELEASE)
endif()

add_subdirectory(usbccgp)
add_subdirectory(usbd)
add_subdirectory(usbehci)
add_subdirectory(usbhub)
add_subdirectory(usbohci)
add_subdirectory(usbport)
add_subdirectory(usbstor)
#add_subdirectory(usbstor_new)
add_subdirectory(usbuhci)
