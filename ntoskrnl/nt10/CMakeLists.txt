
# Kernel routines newer than NT 6.0, for the drivers of the WDDM 3.2 stack.
# They are written against the public declarations of NT 10 and do not look at
# the structures of this kernel, which keep the layout of NT 6.0.
use_wddm_headers()
remove_definitions(-D_NTOSKRNL_)

add_library(ntoskrnl_nt10 STATIC
    extimer.c
    pofx.c
    rbtree.c
    sleep.c)

add_dependencies(ntoskrnl_nt10 bugcodes xdk)
