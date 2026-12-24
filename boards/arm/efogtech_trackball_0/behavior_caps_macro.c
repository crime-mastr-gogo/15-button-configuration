#define DT_DRV_COMPAT zmk_behavior_caps_macro

#include <zephyr/device.h>
#include <zephyr/sys/util.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include "trackball_drag_lock.h"
#include <zmk/hid_indicators.h>
#include <dt-bindings/zmk/hid_usage.h>

struct caps_macro_config {
    struct zmk_behavior_binding normal;
    struct zmk_behavior_binding caps;
};

static int caps_macro_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    const struct device *dev =
        zmk_behavior_get_binding(binding->behavior_dev);

    const struct caps_macro_config *cfg = dev->config;

    /* Cancel only when the macro actually runs. Never type after a failed release. */
    int ret = trackball_drag_lock_cancel();
    if (ret < 0) {
        return ret;
    }

    bool caps_on =
        (zmk_hid_indicators_get_current_profile() &
         BIT(HID_USAGE_LED_CAPS_LOCK - 1)) != 0;

    return zmk_behavior_invoke_binding(
        caps_on ? &cfg->caps : &cfg->normal,
        event,
        true
    );
}

static int caps_macro_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api caps_macro_api = {
    .binding_pressed = caps_macro_pressed,
    .binding_released = caps_macro_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define CAPS_MACRO_INST(n) \
    static const struct caps_macro_config caps_macro_config_##n = { \
        .normal = { \
            .behavior_dev = DEVICE_DT_NAME(DT_INST_PHANDLE(n, normal_macro)), \
        }, \
        .caps = { \
            .behavior_dev = DEVICE_DT_NAME(DT_INST_PHANDLE(n, caps_macro)), \
        }, \
    }; \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, \
        &caps_macro_config_##n, POST_KERNEL, \
        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &caps_macro_api);

DT_INST_FOREACH_STATUS_OKAY(CAPS_MACRO_INST)
