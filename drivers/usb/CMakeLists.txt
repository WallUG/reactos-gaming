# The USB stack (from LiberNT) uses the Windows 7 DDK: IoConnectInterruptEx, the
# USB capability GUIDs, USBD_HANDLE, the processor group and coalescable timer
# routines. The tree defaults to 0x502.
remove_definitions(-D_WIN32_WINNT=0x502)
add_definitions(-D_WIN32_WINNT=0x601)

add_subdirectory(usbccgp)
add_subdirectory(usbd)
add_subdirectory(usbehci)
add_subdirectory(usbhub)
add_subdirectory(usbohci)
add_subdirectory(usbport)
add_subdirectory(usbstor)
#add_subdirectory(usbstor_new)
add_subdirectory(usbuhci)
add_subdirectory(usbxhci)
