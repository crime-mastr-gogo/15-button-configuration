#define DT_DRV_COMPAT zmk_behavior_drag_lock

#include <stdbool.h>
#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <dt-bindings/zmk/pointing.h>
#include "trackball_led_feedback.h"

struct drag_lock_data {
    bool active;
};

static const struct zmk_behavior_binding left_click = {
    .behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(mkp)),
    .param1 = LCLK,
    .param2 = 0,
};

static int drag_lock_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    const struct device *dev =
        zmk_behavior_get_binding(binding->behavior_dev);

    struct drag_lock_data *data = dev->data;

    bool next_state = !data->active;

    int ret = zmk_behavior_invoke_binding(
        &left_click, event, next_state);

    if (ret < 0) {
        return ret;
    }

    data->active = next_state;

    static const struct zaf_report_step steps[] = {
        {.color = {255, 153, 0}, .duration_ms = 100},
        {.color = {0, 0, 0}, .duration_ms = 100},
        {.color = {255, 153, 0}, .duration_ms = 100},
    };

    static const uint16_t vibration[] = {100, 100, 100};

    ret = zaf_report_sequence(
        steps, next_state ? 1 : 3,
        ZAF_REPORT_FADE_NONE, false
    );

    if (ret >= 0) {
        (void)zaf_feedback_play(
            vibration, next_state ? 1 : 3, false
        );
    }

    return ZMK_BEHAVIOR_OPAQUE;
}

static int drag_lock_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api drag_lock_api = {
    .binding_pressed = drag_lock_pressed,
    .binding_released = drag_lock_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define DRAG_LOCK_INST(n) \
    static struct drag_lock_data drag_lock_data_##n = { \
        .active = false \
    }; \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, \
        &drag_lock_data_##n, NULL, POST_KERNEL, \
        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &drag_lock_api);

DT_INST_FOREACH_STATUS_OKAY(DRAG_LOCK_INST)
