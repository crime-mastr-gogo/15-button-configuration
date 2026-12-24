# Patch build-only copies. The west checkouts remain unmodified.
get_filename_component(tb_root "${ZEPHYR_BASE}/.." ABSOLUTE)
set(tb_out "${CMAKE_BINARY_DIR}/trackball_v2")
set(tb_sources
    zmk/app/src/activity.c
    zmk-esb-endpoint/src/esb/esb_endpoint.c
    zmk-ble-shell/src/behaviors/behavior_ble_shell_adv.c
    zmk/app/src/physical_layouts.c
    zmk/app/src/keymap.c
    zmk/app/src/ble.c
    zmk/app/src/pointing/input_listener.c
    zmk-report-rate-limit/src/pointing/input_processor_report_rate_limit.c
    zmk-adaptive-feedback/src/adaptive_feedback.c)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/guard.inc"
    "${CMAKE_CURRENT_LIST_DIR}/recovery.inc"
    "${CMAKE_CURRENT_LIST_DIR}/prepare.py" "${CMAKE_CURRENT_LIST_DIR}/motion.inc")
execute_process(COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/prepare.py"
    "${tb_root}" "${tb_out}" RESULT_VARIABLE tb_rc)
if(NOT tb_rc STREQUAL "0" OR NOT TARGET app)
    message(FATAL_ERROR "Trackball V2 requires the pinned west modules and ZMK app target")
endif()
foreach(rel IN LISTS tb_sources)
    set(src "${tb_root}/${rel}")
    get_filename_component(name "${src}" NAME)
    get_filename_component(dir "${src}" DIRECTORY)
    set(copy "${tb_out}/${name}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
    set_property(SOURCE "${src}" TARGET_DIRECTORY app PROPERTY HEADER_FILE_ONLY TRUE)
    target_sources(app PRIVATE "${copy}")
    set_property(SOURCE "${copy}" TARGET_DIRECTORY app APPEND PROPERTY INCLUDE_DIRECTORIES "${dir}")
endforeach()
set_property(SOURCE "${tb_out}/adaptive_feedback.c" TARGET_DIRECTORY app APPEND PROPERTY COMPILE_OPTIONS -Os)
