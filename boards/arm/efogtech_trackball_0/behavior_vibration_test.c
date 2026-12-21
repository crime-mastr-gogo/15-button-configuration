#define DT_DRV_COMPAT zmk_behavior_vibration_test

#include <stdint.h>
#include <errno.h>
#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk_adaptive_feedback/adaptive_feedback.h>

static int test_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    if (binding->param1 < 10 || binding->param1 > 400) {
        return -EINVAL;
    }

    const uint16_t duration = binding->param1;

    int ret = zaf_feedback_play(&duration, 1, false);

    return ret < 0 ? ret : ZMK_BEHAVIOR_OPAQUE;
}

static int test_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
static const struct behavior_parameter_value_metadata values[] = {
    {
        .display_name = "Duration (ms)",
        .type = BEHAVIOR_PARAMETER_VALUE_TYPE_RANGE,
        .range = {.min = 10, .max = 400},
    },
};

static const struct behavior_parameter_metadata_set sets[] = {
    {
        .param1_values = values,
        .param1_values_len = 1,
    },
};

static const struct behavior_parameter_metadata metadata = {
    .sets = sets,
    .sets_len = 1,
};
#endif

static const struct behavior_driver_api test_api = {
    .binding_pressed = test_pressed,
    .binding_released = test_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &metadata,
#endif
};

#define TEST_INST(n) \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, \
        POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &test_api);

DT_INST_FOREACH_STATUS_OKAY(TEST_INST)
