# rc_add_manifest(<target>): links platform/windows.manifest into a program. windres is called directly, as the project's
# compile options (-mavx2 and so on) are not for it.
find_program(RC_WINDRES NAMES windres x86_64-w64-mingw32-windres REQUIRED)
set(RC_MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}")
function(rc_add_manifest target)
    set(object "${CMAKE_CURRENT_BINARY_DIR}/${target}_manifest.obj")
    add_custom_command(OUTPUT "${object}"
        COMMAND "${RC_WINDRES}" -O coff windows.rc "${object}"
        WORKING_DIRECTORY "${RC_MANIFEST_DIR}"
        DEPENDS "${RC_MANIFEST_DIR}/windows.rc" "${RC_MANIFEST_DIR}/windows.manifest" VERBATIM)
    set_source_files_properties("${object}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(${target} PRIVATE "${object}")
endfunction()
