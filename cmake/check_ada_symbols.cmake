if(NOT NM_TOOL)
    set(NM_TOOL nm)
endif()

if(NOT IS_DIRECTORY "${ADA_OBJ_DIR}")
    message(FATAL_ERROR "Ada object directory not found: ${ADA_OBJ_DIR}")
endif()
if(NOT EXISTS "${ADA_LIB}")
    message(FATAL_ERROR "Ada archive not found: ${ADA_LIB}")
endif()

function(read_symbols input output)
    execute_process(
        COMMAND "${NM_TOOL}" -P "${input}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE symbols
        ERROR_VARIABLE diagnostic
    )
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "nm failed for ${input}\n${diagnostic}")
    endif()
    set("${output}" "${symbols}" PARENT_SCOPE)
endfunction()

file(GLOB ada_objects "${ADA_OBJ_DIR}/*.o")
if(NOT ada_objects)
    message(FATAL_ERROR "No Ada objects found in ${ADA_OBJ_DIR}")
endif()

foreach(object IN LISTS ada_objects)
    read_symbols("${object}" symbols)
    string(REGEX MATCHALL
        "(^|\n)_?(malloc|free|__gnat_malloc|__gnat_free|[^ \t\r\n]*secondary_stack[^ \t\r\n]*)[ \t]+[UuwWvV]([ \t\r\n]|$)"
        forbidden "${symbols}")
    if(forbidden)
        message(FATAL_ERROR "Forbidden undefined references in ${object}: ${forbidden}")
    endif()
endforeach()

read_symbols("${ADA_LIB}" symbols)
foreach(symbol IN ITEMS divinity_init divinity_final div_ada_abi_version
                        div_ada_init div_ada_step_tick)
    if(NOT symbols MATCHES "(^|\n)_?${symbol}[ \t]+[A-TV-Z]([ \t\r\n]|$)")
        message(FATAL_ERROR "Missing defined symbol ${symbol} in ${ADA_LIB}")
    endif()
endforeach()
