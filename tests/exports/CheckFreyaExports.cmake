foreach (_required FREYA_LIB FREYA_DUMP_COMMAND FREYA_EXPECT)
    if (NOT DEFINED ${_required})
        message(FATAL_ERROR "CheckFreyaExports: ${_required} is required")
    endif ()
endforeach ()

if (NOT EXISTS "${FREYA_LIB}")
    message(FATAL_ERROR "CheckFreyaExports: ${FREYA_LIB} does not exist")
endif ()

execute_process(
        COMMAND ${FREYA_DUMP_COMMAND} "${FREYA_LIB}"
        OUTPUT_VARIABLE _dump
        ERROR_VARIABLE _dump_err
        RESULT_VARIABLE _dump_rc)
if (NOT _dump_rc EQUAL 0)
    message(FATAL_ERROR
            "CheckFreyaExports: symbol dump failed (${_dump_rc}): ${_dump_err}")
endif ()
if (_dump STREQUAL "")
    message(FATAL_ERROR "CheckFreyaExports: symbol dump is empty")
endif ()

set(_missing "")
foreach (_name IN LISTS FREYA_EXPECT)
    string(LENGTH "${_name}" _len)
    set(_pattern "_Z(TV|TI|TS)?NK?3fra${_len}${_name}")
    string(REGEX MATCH "${_pattern}" _hit "${_dump}")
    if (_hit STREQUAL "")
        list(APPEND _missing "fra::${_name}")
    endif ()
endforeach ()

set(_leaked "")
foreach (_name IN LISTS FREYA_FORBID)
    string(LENGTH "${_name}" _len)
    set(_pattern "_Z(TV|TI|TS)?NK?3fra${_len}${_name}")
    string(REGEX MATCH "${_pattern}" _hit "${_dump}")
    if (NOT _hit STREQUAL "")
        list(APPEND _leaked "fra::${_name}")
    endif ()
endforeach ()

if (_missing)
    message(FATAL_ERROR
            "CheckFreyaExports: marked FRA_API but not exported: ${_missing}")
endif ()
if (_leaked)
    message(FATAL_ERROR
            "CheckFreyaExports: internal symbols exported: ${_leaked}")
endif ()

list(LENGTH FREYA_EXPECT _expected_count)
list(LENGTH FREYA_FORBID _forbidden_count)
message(STATUS
        "CheckFreyaExports: ${_expected_count} exported names found, "
        "${_forbidden_count} internal names hidden")
