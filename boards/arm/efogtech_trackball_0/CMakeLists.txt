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
