zephyr_library()
zephyr_library_sources(optimizations.c)
zephyr_library_sources(efogtech_trackball_0.c)
zephyr_library_include_directories(${ZEPHYR_BASE}/drivers)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fmacro-prefix-map=${CMAKE_SOURCE_DIR}=.")
zephyr_library_sources(behavior_drag_lock.c)
target_link_options(
    zephyr_interface INTERFACE
    "-Wl,--wrap=zmk_hid_mouse_clear"
)
zephyr_library_sources(behavior_scroll_mode.c)
target_link_options(zephyr_interface INTERFACE "-Wl,--wrap=zmk_hid_mouse_scroll_set")
zephyr_library_sources(behavior_vibration_toggle.c)
zephyr_library_sources(behavior_led_toggle.c)
zephyr_library_sources(behavior_sensitivity_levels.c)
zephyr_library_sources(behavior_status_report.c)
zephyr_library_sources(trackball_led_feedback.c)
zephyr_library_sources(behavior_device_confirmation.c)

# Size-optimise custom controls and feedback only.
set_property(SOURCE
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_drag_lock.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_led_toggle.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_vibration_toggle.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_sensitivity_levels.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_status_report.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_device_confirmation.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/trackball_led_feedback.c"
    APPEND PROPERTY COMPILE_OPTIONS -Os
)
zephyr_library_sources(behavior_caps_macro.c)

# Additional cold-path size optimisation
set_property(SOURCE
    "${CMAKE_CURRENT_SOURCE_DIR}/efogtech_trackball_0.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/behavior_caps_macro.c"
    APPEND PROPERTY COMPILE_OPTIONS -Os
)

# Optimise acceleration-curve configuration commands,
# but not the acceleration calculations themselves.
get_filename_component(
    trackball_accel_shell
    "${ZEPHYR_BASE}/../zmk-acceleration-curves/src/shell/accel_curve_shell.c"
    ABSOLUTE
)

if(TARGET app AND EXISTS "${trackball_accel_shell}")
    set_property(
        SOURCE "${trackball_accel_shell}"
        TARGET_DIRECTORY app
        APPEND PROPERTY COMPILE_OPTIONS -Os
    )
endif()

# Diagnostic branch only. Read the finished ELF without changing compiler flags.
if("$ENV{GITHUB_REF}" STREQUAL "refs/heads/diagnostic-v2-memory")
    add_custom_target(trackball_memory_report ALL
        COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/memory_report.py"
            --measure "${CMAKE_BINARY_DIR}/zephyr/zmk.elf" "${CMAKE_NM}"
        DEPENDS "${CMAKE_BINARY_DIR}/zephyr/zmk.elf"
        VERBATIM)
endif()
