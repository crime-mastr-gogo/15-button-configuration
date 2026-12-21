#define DT_DRV_COMPAT zmk_behavior_sensitivity_levels
#include "trackball_led_feedback.h"

#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/atomic.h>
#include <drivers/input_processor.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <drivers/behavior.h>
#include <drivers/p2sm_runtime.h>
#include <zmk/behavior.h>

#define LEVEL_COUNT 20
#define DEFAULT_LEVEL 7

static const uint16_t drag_gain_percent[] = {
    40, 50, 60, 70, 80,
    90, 100, 110, 120, 130,
    150, 170, 190, 210, 230,
    250, 275, 300, 325, 350
};

BUILD_ASSERT(ARRAY_SIZE(drag_gain_percent) == LEVEL_COUNT);

static atomic_t active_drag_level = ATOMIC_INIT(DEFAULT_LEVEL);

uint8_t trackball_get_drag_level(void) {
    return (uint8_t)atomic_get(&active_drag_level);
}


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
    uint8_t drag;
};

static struct sensitivity_selection selected = {
    .pointer = DEFAULT_LEVEL,
    .twist = DEFAULT_LEVEL,
    .drag = DEFAULT_LEVEL,
};

/* These functions will also be useful for future status reports. */
uint8_t trackball_get_pointer_level(void) {
    return selected.pointer;
}

uint8_t trackball_get_twist_level(void) {
    return selected.twist;
}

static void apply_levels(void) {
    const float move = pointer_levels[selected.pointer - 1];
    const float twist = twist_levels[selected.twist - 1];

    if (p2sm_get_move_coef() != move) {
        p2sm_set_move_coef(move);
    }

    if (p2sm_get_twist_coef() != twist) {
        p2sm_set_twist_coef(twist);
    }

    atomic_set(&active_drag_level, selected.drag);
}

/* Read the saved level numbers during startup. */
static bool loaded_v2;

static int sensitivity_settings_set(
    const char *name, size_t len,
    settings_read_cb read_cb, void *cb_arg) {

    const bool version2 = strcmp(name, "levels_v2") == 0;

    if (!version2 && strcmp(name, "levels") != 0) {
        return -ENOENT;
    }

    if (!version2 && loaded_v2) {
        return 0;
    }

    struct sensitivity_selection saved = {
        .pointer = DEFAULT_LEVEL,
        .twist = DEFAULT_LEVEL,
        .drag = DEFAULT_LEVEL,
    };

    const size_t expected = version2 ? sizeof(saved) : 2;

    if (len != expected) {
        return -EINVAL;
    }

    int ret = read_cb(cb_arg, &saved, expected);

    if (ret < 0) {
        return ret;
    }

    if (ret != (int)expected ||
        saved.pointer < 1 || saved.pointer > LEVEL_COUNT ||
        saved.twist < 1 || saved.twist > LEVEL_COUNT ||
        saved.drag < 1 || saved.drag > LEVEL_COUNT) {
        return -EINVAL;
    }

    selected = saved;

    if (version2) {
        loaded_v2 = true;
    }

    return 0;
}

/* Apply restored sensitivity after settings loading. */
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
        "custom_sensitivity/levels_v2", &next, sizeof(next));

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
    if (action == 5 || action == 6) {
        static const enum trackball_led_color colors[] = {
            TRACKBALL_LED_YELLOW
        };

        (void)trackball_led_pulses(
            colors, 1, 100, 0,
            ZAF_REPORT_FADE_NONE, false, 1, 75
        );

        return;
    }

    if (action == 4) {
        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_BLUE,
            TRACKBALL_LED_GREEN,
            TRACKBALL_LED_BLUE,
            TRACKBALL_LED_GREEN
        };

        (void)trackball_led_pulses(
            colors, 4, 150, 150,
            ZAF_REPORT_FADE_NONE, false, 4, 100
        );
    } else {
        const enum trackball_led_color colors[] = {
            action < 2 ? TRACKBALL_LED_BLUE : TRACKBALL_LED_GREEN
        };

        (void)trackball_led_pulses(
            colors, 1, 100, 0,
            ZAF_REPORT_FADE_NONE, false, 1, 75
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
        next.drag = DEFAULT_LEVEL;
        break;

    case 5:
        if (next.drag < LEVEL_COUNT) {
            next.drag++;
        }
        break;

    case 6:
        if (next.drag > 1) {
            next.drag--;
        }
        break;

    default:
        return -EINVAL;
    }

    /* Stop at minimum and maximum; never wrap. */
    if (next.pointer == selected.pointer &&
        next.twist == selected.twist &&
        next.drag == selected.drag) {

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


/* Only the drag-scroll processing path uses this gain. */
static int drag_sensitivity_process(
    const struct device *dev,
    struct input_event *event,
    uint32_t param1,
    uint32_t param2,
    struct zmk_input_processor_state *state) {

    if (event->type != INPUT_EV_REL) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    uint8_t axis;

    if (event->code == INPUT_REL_WHEEL) {
        axis = 0;
    } else if (event->code == INPUT_REL_HWHEEL) {
        axis = 1;
    } else {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    const uint8_t level = trackball_get_drag_level();

    if (level < 1 || level > LEVEL_COUNT) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    static uint8_t previous_level[2] = {
        DEFAULT_LEVEL, DEFAULT_LEVEL
    };

    int16_t *remainder = state ? state->remainder : NULL;

    if (previous_level[axis] != level) {
        if (remainder) {
            *remainder = 0;
        }

        previous_level[axis] = level;
    }

    const uint16_t gain = drag_gain_percent[level - 1];

    /* Unity gain preserves the existing scroll path exactly. */
    if (gain == 100) {
        if (remainder) {
            *remainder = 0;
        }

        return ZMK_INPUT_PROC_CONTINUE;
    }

    int32_t total =
        CLAMP(event->value, INT16_MIN, INT16_MAX) *
        (int32_t)gain;

    if (remainder) {
        total += *remainder;
    }

    const int32_t scaled = total / 100;

    if (remainder) {
        *remainder = total - scaled * 100;
    }

    /* Leave headroom for downstream resolution remainders. */
    event->value = CLAMP(
        scaled, INT16_MIN + 16, INT16_MAX - 16
    );

    return ZMK_INPUT_PROC_CONTINUE;
}

static const struct zmk_input_processor_driver_api
drag_sensitivity_processor_api = {
    .handle_event = drag_sensitivity_process,
};

DEVICE_DT_DEFINE(
    DT_NODELABEL(zip_drag_sensitivity),
    NULL, NULL, NULL, NULL,
    POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
    &drag_sensitivity_processor_api
);
