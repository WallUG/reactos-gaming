
use_wddm_headers()

add_library(wddm_displib STATIC displib.c)
add_dependencies(wddm_displib bugcodes xdk)
