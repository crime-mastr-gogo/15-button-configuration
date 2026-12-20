#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <zmk_adaptive_feedback/adaptive_feedback.h>

enum trackball_led_color {
    TRACKBALL_LED_OFF,
    TRACKBALL_LED_BLUE,
    TRACKBALL_LED_GREEN,
    TRACKBALL_LED_AMBER,
    TRACKBALL_LED_RED,
    TRACKBALL_LED_YELLOW,
    TRACKBALL_LED_MAGENTA,
    TRACKBALL_LED_WHITE,
    TRACKBALL_LED_COLOR_COUNT
};

int trackball_led_pulses(
    const enum trackball_led_color *colors,
    uint8_t count,
    uint16_t on_ms,
    uint16_t off_ms,
    enum zaf_report_fade fade,
    bool exclusive,
    uint8_t vibration_count,
    uint16_t vibration_ms
);
