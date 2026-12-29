
if(ARCH STREQUAL "i386")
    set(SARCH "pc" CACHE STRING
    "Sub-architecture to build for. Specify one of:
     pc pc98 xbox")
elseif(ARCH STREQUAL "amd64")
    set(SARCH "" CACHE STRING
    "Sub-architecture to build for.")
elseif(ARCH STREQUAL "arm")
    set(SARCH "omap3-zoom2" CACHE STRING
    "Sub-architecture (board) to build for. Specify one of:
     kurobox versatile omap3-zoom2 omap3-beagle")
elseif(ARCH STREQUAL "arm64")
    # By design, arm64 kernels and OSes should be intercompatible, but
    # due to SoC vendors seemingly not being able to follow ARM design guidelines
    # properly, there might be a need for board-specific builds later on...
    set(SARCH "" CACHE STRING
    "Sub-architecture (board) to build for.")
endif()

if(ARCH STREQUAL "i386")
    set(OARCH "pentium" CACHE STRING
    "Generate instructions for this CPU type. Specify one of:
     pentium, pentiumpro")
elseif(ARCH STREQUAL "amd64")
    set(OARCH "athlon64" CACHE STRING
    "Generate instructions for this CPU type. Specify one of:
     k8 opteron athlon64 athlon-fx")
elseif(ARCH STREQUAL "arm")
    set(OARCH "armv7-a" CACHE STRING
    "Generate instructions for this CPU type. Specify one of:
     armv5te armv7-a")
elseif(ARCH STREQUAL "arm64")
    # This should not be bumped unless REALLY needed, because (as of 2021)
    # there are still new designs using the original A53 cores w/ armv8.0.
    set(OARCH "armv8-a" CACHE STRING
    "Generate instructions for this CPU type. Specify one of:
     armv8-a armv8.1-a armv8.2-a armv8.3-a armv8.4-a armv8.5-a armv8.6-a")
endif()

if(ARCH STREQUAL "i386" OR ARCH STREQUAL "amd64")
    set(TUNE "generic" CACHE STRING
    "Which CPU ReactOS should be optimized for.")
elseif(ARCH STREQUAL "arm")
    set(TUNE "generic-armv7-a" CACHE STRING
    "Which CPU ReactOS should be optimized for.")
elseif(ARCH STREQUAL "arm64")
    set(TUNE "generic" CACHE STRING
    "Which CPU ReactOS should be optimized for.")
endif()

set(OPTIMIZE "4" CACHE STRING
"What level of optimization to use.
 0 = Off
 1 = Optimize for size (-Os) with some additional options
 2 = Optimize for size (-Os)
 3 = Optimize debugging experience (-Og)
 4 = Optimize (-O1)
 5 = Optimize even more (-O2)
 6 = Optimize yet more (-O3)
 7 = Disregard strict standards compliance (-Ofast)")

set(LTCG FALSE CACHE BOOL
"Whether to build with link-time code generation")

set(GDB FALSE CACHE BOOL
"Whether to use by default KDGDB.DLL instead of KDCOM.DLL for debugging with GDB.
Mainly used for cloud-based ReactOS development using Gitpod and Docker.
If you don't use GDB, don't enable this.")

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(DBG FALSE CACHE BOOL
"Whether to compile for debugging.")
else()
    set(DBG TRUE CACHE BOOL
"Whether to compile for debugging.")
endif()

if(MSVC)
    set(KDBG FALSE CACHE BOOL
"Whether to compile in the integrated kernel debugger.")
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        set(_WINKD_ FALSE CACHE BOOL "Whether to compile with the KD protocol.")
    else()
        set(_WINKD_ TRUE CACHE BOOL "Whether to compile with the KD protocol.")
    endif()
else()
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        set(KDBG FALSE CACHE BOOL "Whether to compile in the integrated kernel debugger.")
    else()
        set(KDBG TRUE CACHE BOOL "Whether to compile in the integrated kernel debugger.")
    endif()
    set(_WINKD_ FALSE CACHE BOOL "Whether to compile with the KD protocol.")
endif()

cmake_dependent_option(ISAPNP_ENABLE "Whether to enable the ISA PnP support." ON
                       "ARCH STREQUAL i386 AND NOT SARCH STREQUAL xbox" OFF)

set(GENERATE_DEPENDENCY_GRAPH FALSE CACHE BOOL
"Whether to create a GraphML dependency graph of DLLs.")

if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    option(_PREFAST_ "Whether to enable PREFAST while compiling." OFF)
    option(_VS_ANALYZE_ "Whether to enable static analysis while compiling." OFF)
    # RTC are incompatible with compiler optimizations.
    cmake_dependent_option(RUNTIME_CHECKS "Whether to enable runtime checks on MSVC" ON
                           "CMAKE_BUILD_TYPE STREQUAL Debug" OFF)
endif()

if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    option(STACK_PROTECTOR "Whether to enable the GCC stack checker while compiling" OFF)
endif()

set(USE_DUMMY_PSEH FALSE CACHE BOOL
"Whether to disable PSEH support.")

# The NT version the whole tree is built for: _WIN32_WINNT and WINVER of every
# module, so the structures, prototypes and offsets that the loader, the
# kernel, the drivers and the user-mode code share. 0x600 is Windows NT 6.0.
set(REACTOS_TARGET_NT "0x600" CACHE STRING
"The NT version the system is built for (0x600).")
set_property(CACHE REACTOS_TARGET_NT PROPERTY STRINGS "0x600")

if(REACTOS_TARGET_NT STREQUAL "0x600")
    # NTDDI_VISTASP2: sdkddkver.h derives the same value from _WIN32_WINNT
    set(REACTOS_TARGET_NTDDI "0x06000200")
    # The image and OS versions of the PE headers
    set(REACTOS_TARGET_NT_MAJOR 6)
    set(REACTOS_TARGET_NT_MINOR 0)
else()
    message(FATAL_ERROR "REACTOS_TARGET_NT=${REACTOS_TARGET_NT} is not supported, use 0x600")
endif()

set(DLL_EXPORT_VERSION "0xA00" CACHE STRING
"The NT version the user mode DLLs target.")

# WoW64: a 64-bit build runs 32-bit x86 programs. The 32-bit half (the i386
# ntdll, the system DLLs and the programs of SysWOW64) comes from a nested i386
# build of the same tree, configured by sdk/cmake/wow64.cmake.
cmake_dependent_option(ENABLE_WOW64 "Whether to build the 32-bit WoW64 subsystem." ON
                       "ARCH STREQUAL amd64" OFF)

# Set by the nested build that wow64.cmake configures: marks this i386 tree as
# the 32-bit guest half of an amd64 WoW64 build.
cmake_dependent_option(WOW64_I386_RUNTIME
                       "Whether this i386 build provides the 32-bit guest half of WoW64." OFF
                       "ARCH STREQUAL i386" OFF)
# Drivers and programs of LiberNT that replace the ones of ReactOS. The i386 build
# keeps the configuration validated on the real PC.
if(ARCH STREQUAL "amd64")
    set(_libernt_drivers ON)
else()
    set(_libernt_drivers OFF)
endif()
# The WDDM 3.2 graphics kernel of LiberNT (drivers/directx), with its software
# adapter and the native Direct3D 10-12 runtimes, instead of the WDDM 1.x one of
# drivers/wddm. The NVIDIA 365.19 driver runs on both.
option(NT6_WDDM_LIBERNT "Build the WDDM 3.2 graphics stack from LiberNT." ${_libernt_drivers})
set(NT6_BASICRENDER_DIR "" CACHE PATH "Output of tools/nt6/mesa/build.sh: amd64 and i386 directories with the user mode drivers of BasicRender")
option(NT6_STORPORT_LIBERNT "Build storport from LiberNT and its NVM Express miniport." ${_libernt_drivers})
# This one can write, the one of ReactOS is read-only
option(NT6_NTFS_LIBERNT "Build the NTFS file system driver from LiberNT." ${_libernt_drivers})
# hidclass, hidparse, hidusb, kbdhid, mouhid and the drivers of the Xbox and Sony
# controllers that the XInput libraries read. The keyboard and the mouse use it too.
option(NT6_HID_LIBERNT "Build the HID stack and the game controller drivers from LiberNT." ${_libernt_drivers})
option(NT6_TASKMGR_LIBERNT "Build the task manager from LiberNT, with GPU and sensor pages." ${_libernt_drivers})
# The kernel looks at the signature of the drivers. Unless Control\CI says otherwise
# it only reports the ones that nobody signed. It needs Python 3 to build.
option(NT6_DRIVER_SIGNING "Check the signatures of the drivers in the kernel." ${_libernt_drivers})
# Miniport for the VGA of QEMU with the paging contract of a WDDM 1.3 GPU. It takes
# the display from BasicDisplay: only for the test images.
option(NT6_WDDM13_TEST "Put the WDDM 1.3 test miniport in the images." OFF)
# The amd64 ntoskrnl.exe and hal.dll are the multiprocessor ones, like in every
# Windows x64 since Vista. /NUMPROC=1 in the boot options stays with one processor.
option(NT6_AMD64_SMP "Build ntoskrnl.exe and hal.dll of amd64 with multiprocessor support." ON)
# In amd64 an idle processor always takes the threads that wait for another one.
# OFF brings back the ntkrnlmp.exe for x86 where each one only runs its own.
option(NT6_I386_SHARE_THREADS "Let the processors share the ready threads in ntkrnlmp.exe of i386." ON)
option(NT6_PRODUCT_VERSION "Report Windows NT 6.0.6002 as the product version" ON)
option(NT6_USB_TRACE "Keep the DPRINT1 of the USB and HID drivers in release builds" OFF)
