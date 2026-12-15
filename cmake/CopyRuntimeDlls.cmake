foreach (_dll IN LISTS FREYA_RUNTIME_DLLS)
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "${FREYA_RUNTIME_DLL_DIR}")
endforeach ()
