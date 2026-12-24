#define DT_DRV_COMPAT zmk_behavior_status_report

#include <stdbool.h>
#include <stdint.h>
#include <errno.h>

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/ble.h>
#include <zmk/battery.h>
#include <drivers/behavior_rate_limit_runtime.h>
#include <zmk_adaptive_feedback/adaptive_feedback.h>

#include "trackball_status_report.h"
#include "trackball_led_feedback.h"

extern uint8_t trackball_get_pointer_level(void);
extern uint8_t trackball_get_twist_level(void);
extern uint8_t trackball_get_drag_level(void);

static const struct zaf_rgb blue = {0, 102, 255};
static const struct zaf_rgb green = {0, 255, 0};
static const struct zaf_rgb red = {255, 0, 0};

/* Long and short pulse timings. */
#define LONG_PULSE_MS  600
#define SHORT_PULSE_MS 200
#define PULSE_GAP_MS   200
#define GROUP_GAP_MS   500

/* All supported reports fit within 16 intervals. */
#define MAX_INTERVALS 16

struct status_report_config {
    uint8_t action;
};

static int report_count(struct zaf_rgb color,
                        uint8_t long_count,
                        uint8_t short_count) {
    struct zaf_report_step steps[MAX_INTERVALS];
    uint16_t vibration[MAX_INTERVALS];

    uint8_t count = 0;
    uint8_t vibration_count = 0;

    uint8_t total = long_count + short_count;

    /* Battery percentage rounded to zero. */
    if (total == 0) {
        const uint16_t empty[] = {1000};
        const uint16_t empty_vibration[] = {400};

        int ret = zaf_report_start(red, false, empty, 1);

        return ret < 0
            ? ret
            : zaf_feedback_play(empty_vibration, 1, false);
    }

    if ((2U * total - 1U) > MAX_INTERVALS) {
        return -EINVAL;
    }

    for (uint8_t i = 0; i < total; i++) {
        const bool is_long = i < long_count;

        const uint16_t led_ms =
            is_long ? LONG_PULSE_MS : SHORT_PULSE_MS;

        const uint16_t vibration_ms =
            is_long ? 150 : 75;

        steps[count++] = (struct zaf_report_step){
            .color = is_long
                ? color
                : (struct zaf_rgb){255, 255, 255},
            .duration_ms = led_ms,
        };

        vibration[vibration_count++] = vibration_ms;

        if (i + 1U < total) {
            const uint16_t gap_ms =
                (i + 1U == long_count && short_count > 0)
                    ? GROUP_GAP_MS : PULSE_GAP_MS;

            steps[count++] = (struct zaf_report_step){
                .color = {0, 0, 0},
                .duration_ms = gap_ms,
            };

            vibration[vibration_count++] =
                led_ms + gap_ms - vibration_ms;
        }
    }

    int ret = zaf_report_sequence(
        steps, count, ZAF_REPORT_FADE_NONE, false
    );

    return ret < 0
        ? ret
        : zaf_feedback_play(
            vibration, vibration_count, false
        );
}

static int report_level(struct zaf_rgb color, uint8_t level) {
    if (level < 1 || level > 20) {
        return -ERANGE;
    }

    return report_count(color, level / 5U, level % 5U);
}

/* Temporary battery shortcut override. Each query starts a new trial. */
extern unsigned int tb_probe_read(void);
static int report_battery(void) {
    static const struct zaf_rgb colors[] = {
        {0,102,255}, {0,102,255}, {255,0,0}, {255,153,0},
        {0,255,255}, {255,0,255}, {255,255,255}, {0,255,0}
    };
    static const uint16_t intervals[] = {600, 300, 600};
    unsigned int result = tb_probe_read();
    return zaf_report_start(colors[result], false, intervals, result == 1 ? 3 : 1);
}

/* Shared by the automatic toggle indication and status report. */
int trackball_report_scroll_mode(bool high_res) {
    const uint16_t intervals[] = {
        150, 150,
        150, 150,
        150, 150
    };

    static const uint16_t vibration[] = {
        75, 225, 75, 225, 75
    };

    int ret = zaf_report_start(
        high_res ? blue : green,
        false,
        intervals,
        6
    );

    if (ret < 0) {
        return ret;
    }

    ret = zaf_feedback_play(vibration, 5, false);

    return ret < 0 ? ret : 0;
}


/* Levels 1-4 limit Bluetooth reports; level 5 is unrestricted. */
static const uint8_t rate_intervals[] = {8, 6, 4, 2, 0};

static const struct zaf_rgb rate_colors[] = {
    {0, 102, 255},
    {0, 255, 255},
    {0, 255, 0},
    {255, 153, 0},
    {255, 0, 0},
};

static int report_rate_level(bool cycle) {
    uint8_t current = behavior_rate_limit_get_current_ms();
    int index = -1;

    for (int i = 0; i < 5; i++) {
        if (rate_intervals[i] == current) {
            index = i;
            break;
        }
    }

    if (cycle) {
        index = (index + 1) % 5;

        behavior_rate_limit_set_current_ms(
            rate_intervals[index]
        );
    }

    if (index < 0) {
        return -ERANGE;
    }

    static const uint16_t led_ms[] = {500};
    static const uint16_t vibration_ms[] = {100};

    int ret = zaf_report_start(
        rate_colors[index],
        false,
        led_ms,
        1
    );

    if (ret < 0) {
        return ret;
    }

    return zaf_feedback_play(
        vibration_ms, 1, false
    );
}

static int status_report_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    const struct device *dev =
        zmk_behavior_get_binding(binding->behavior_dev);

    const struct status_report_config *cfg = dev->config;

    int ret;

    switch (cfg->action) {
    case 0:
        ret = report_level(green, trackball_get_twist_level());
        break;

    case 1:
        ret = zaf_report_profile(zmk_ble_active_profile_index());
        break;

    case 2:
        ret = report_level(blue, trackball_get_pointer_level());
        break;

    case 3:
        ret = trackball_report_scroll_mode(
            trackball_scroll_is_high_res()
        );
        break;

    case 4:
        ret = report_battery();
        break;

    case 5: {
        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_MAGENTA,
            TRACKBALL_LED_MAGENTA
        };

        ret = trackball_led_pulses(
            colors, 2, 100, 100,
            ZAF_REPORT_FADE_NONE, false, 1, 75
        );
        break;
    }

    case 6:
        ret = report_rate_level(true);
        break;

    case 7:
        ret = report_rate_level(false);
        break;

    case 8:
        ret = report_level(
            (struct zaf_rgb){255, 208, 0},
            trackball_get_drag_level()
        );
        break;

    default:
        return -EINVAL;
    }

    return ret < 0 ? ret : ZMK_BEHAVIOR_OPAQUE;
}

static int status_report_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api status_report_api = {
    .binding_pressed = status_report_pressed,
    .binding_released = status_report_released,

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define STATUS_REPORT_INST(n) \
    static const struct status_report_config report_config_##n = { \
        .action = DT_INST_PROP(n, action), \
    }; \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, \
        &report_config_##n, POST_KERNEL, \
        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &status_report_api);

DT_INST_FOREACH_STATUS_OKAY(STATUS_REPORT_INST)
