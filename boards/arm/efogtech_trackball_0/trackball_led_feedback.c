#include <errno.h>
#include <zephyr/sys/util.h>
#include "trackball_led_feedback.h"

static const struct zaf_rgb palette[] = {
    [TRACKBALL_LED_OFF] = {0, 0, 0},
    [TRACKBALL_LED_BLUE] = {0, 102, 255},
    [TRACKBALL_LED_GREEN] = {0, 255, 0},
    [TRACKBALL_LED_AMBER] = {255, 153, 0},
    [TRACKBALL_LED_RED] = {255, 0, 0},
    [TRACKBALL_LED_YELLOW] = {255, 208, 0},
    [TRACKBALL_LED_MAGENTA] = {255, 0, 255},
    [TRACKBALL_LED_WHITE] = {255, 255, 255},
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
) {
    if (!colors || count == 0 || count > 8 || on_ms == 0 ||
        vibration_count > count ||
        (vibration_count > 0 && vibration_ms == 0) ||
        (vibration_count > 1 &&
         vibration_ms > (uint32_t)on_ms + off_ms)) {
        return -EINVAL;
    }

    struct zaf_report_step steps[16];
    uint8_t n = 0;

    for (uint8_t i = 0; i < count; i++) {
        if ((unsigned int)colors[i] >= TRACKBALL_LED_COLOR_COUNT) {
            return -EINVAL;
        }

        steps[n++] = (struct zaf_report_step){
            .color = palette[colors[i]],
            .duration_ms = on_ms,
        };

        if (off_ms > 0) {
            steps[n++] = (struct zaf_report_step){
                .color = palette[TRACKBALL_LED_OFF],
                .duration_ms = off_ms,
            };
        }
    }

    int led_duration = zaf_report_sequence(
        steps, n, fade, exclusive
    );

    if (led_duration < 0 || vibration_count == 0) {
        return led_duration;
    }

    uint16_t pattern[15];
    uint8_t p = 0;

    for (uint8_t i = 0; i < vibration_count; i++) {
        pattern[p++] = vibration_ms;

        if (i + 1U < vibration_count) {
            pattern[p++] = on_ms + off_ms - vibration_ms;
        }
    }

    int vibration_duration =
        zaf_feedback_play(pattern, p, exclusive);

    return vibration_duration < 0
        ? vibration_duration
        : MAX(led_duration, vibration_duration);
}
