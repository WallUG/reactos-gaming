nt6_enable_contracts()

add_library(nt6_contract_probe nt6_contracts_x86.c)
add_dependencies(nt6_contract_probe xdk psdk bugcodes)
