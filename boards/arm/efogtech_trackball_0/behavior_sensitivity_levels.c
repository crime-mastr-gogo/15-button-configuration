#define DT_DRV_COMPAT zmk_behavior_sensitivity_levels
#include "trackball_led_feedback.h"

#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>
#include <drivers/behavior.h>
#include <drivers/p2sm_runtime.h>
#include <zmk/behavior.h>

#if IS_ENABLED(CONFIG_ZMK_FEEDBACK_COMMON)
#include <zmk/feedback_common/feedback_gpio.h>
#endif

#define LEVEL_COUNT 20
#define DEFAULT_LEVEL 7

static const float pointer_levels[] = {
    0.100000f, 0.116667f, 0.133333f, 0.150000f, 0.166667f,
    0.183333f, 0.200000f, 0.216667f, 0.233333f, 0.250000f,

    0.305000f, 0.360000f, 0.415000f, 0.470000f, 0.525000f,
    0.580000f, 0.635000f, 0.690000f, 0.745000f, 0.800000f
};

static const float twist_levels[] = {
    0.100000f, 0.116667f, 0.133333f, 0.150000f, 0.166667f,
    0.183333f, 0.200000f, 0.216667f, 0.233333f, 0.250000f,

    0.325000f, 0.400000f, 0.475000f, 0.550000f, 0.625000f,
    0.700000f, 0.775000f, 0.850000f, 0.925000f, 1.000000f
};

BUILD_ASSERT(ARRAY_SIZE(pointer_levels) == LEVEL_COUNT);
BUILD_ASSERT(ARRAY_SIZE(twist_levels) == LEVEL_COUNT);

/* The saved level numbers are the authoritative settings. */
struct sensitivity_selection {
    uint8_t pointer;
    uint8_t twist;
};

static struct sensitivity_selection selected = {
    .pointer = DEFAULT_LEVEL,
    .twist = DEFAULT_LEVEL,
};

/* These functions will also be useful for future status reports. */
uint8_t trackball_get_pointer_level(void) {
    return selected.pointer;
}

uint8_t trackball_get_twist_level(void) {
    return selected.twist;
}

static void apply_levels(void) {
    p2sm_set_move_coef(pointer_levels[selected.pointer - 1]);
    p2sm_set_twist_coef(twist_levels[selected.twist - 1]);
}

/* Read the saved level numbers during startup. */
static int sensitivity_settings_set(
    const char *name, size_t len,
    settings_read_cb read_cb, void *cb_arg) {

    struct sensitivity_selection saved;

    if (strcmp(name, "levels") != 0) {
        return -ENOENT;
    }

    if (len != sizeof(saved)) {
        return -EINVAL;
    }

    int ret = read_cb(cb_arg, &saved, sizeof(saved));

    if (ret < 0) {
        return ret;
    }

    if (ret != sizeof(saved) ||
        saved.pointer < 1 || saved.pointer > LEVEL_COUNT ||
        saved.twist < 1 || saved.twist > LEVEL_COUNT) {
        return -EINVAL;
    }

    selected = saved;

    return 0;
}

/* Apply levels after the existing mixer settings have loaded. */
static int sensitivity_settings_commit(void) {
    apply_levels();
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(
    custom_sensitivity, "custom_sensitivity", NULL,
    sensitivity_settings_set,
    sensitivity_settings_commit, NULL);

/* Save immediately whenever a selected level changes. */
static int save_levels(struct sensitivity_selection next) {

    int ret = settings_save_one(
        "custom_sensitivity/levels", &next, sizeof(next));

    if (ret < 0) {
        return ret;
    }

    selected = next;
    apply_levels();

    return 0;
}

struct sensitivity_action_config {
    uint8_t action;
};

static void report_sensitivity_change(uint8_t action) {
    if (action == 4) {
        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_BLUE,
            TRACKBALL_LED_GREEN,
            TRACKBALL_LED_BLUE,
            TRACKBALL_LED_GREEN
        };

        (void)trackball_led_pulses(
            colors, 4, 200, 150,
            ZAF_REPORT_FADE_NONE, false, 4, 150
        );
    } else {
        const enum trackball_led_color colors[] = {
            action < 2 ? TRACKBALL_LED_BLUE : TRACKBALL_LED_GREEN
        };

        (void)trackball_led_pulses(
            colors, 1, 200, 0,
            ZAF_REPORT_FADE_NONE, false, 1, 80
        );
    }
}

static int sensitivity_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    const struct device *dev =
        zmk_behavior_get_binding(binding->behavior_dev);

    const struct sensitivity_action_config *cfg = dev->config;

    struct sensitivity_selection next = selected;

    switch (cfg->action) {

    case 0:
        if (next.pointer < LEVEL_COUNT) {
            next.pointer++;
        }
        break;

    case 1:
        if (next.pointer > 1) {
            next.pointer--;
        }
        break;

    case 2:
        if (next.twist < LEVEL_COUNT) {
            next.twist++;
        }
        break;

    case 3:
        if (next.twist > 1) {
            next.twist--;
        }
        break;

    case 4:
        next.pointer = DEFAULT_LEVEL;
        next.twist = DEFAULT_LEVEL;
        break;

    default:
        return -EINVAL;
    }

    /* Stop at minimum and maximum; never wrap. */
    if (next.pointer == selected.pointer &&
        next.twist == selected.twist) {

        if (cfg->action == 4) {
            apply_levels();
            report_sensitivity_change(4);
        }

        return ZMK_BEHAVIOR_OPAQUE;
    }

    int ret = save_levels(next);

    if (ret < 0) {
        return ret;
    }

#if IS_ENABLED(CONFIG_ZMK_FEEDBACK_COMMON)
    /* Retain the original sensitivity adjustment feedback. */
    if (cfg->action != 4) {
        fbc_trigger(65);
    }
#endif

    report_sensitivity_change(cfg->action);

    return ZMK_BEHAVIOR_OPAQUE;
}

static int sensitivity_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api sensitivity_api = {
    .binding_pressed = sensitivity_pressed,
    .binding_released = sensitivity_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define SENSITIVITY_INST(n) \
    static const struct sensitivity_action_config config_##n = { \
        .action = DT_INST_PROP(n, action) \
    }; \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &config_##n, \
        POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &sensitivity_api);

DT_INST_FOREACH_STATUS_OKAY(SENSITIVITY_INST)
