#define DT_DRV_COMPAT zmk_behavior_led_toggle

#include <stdint.h>
#include <errno.h>
#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk_adaptive_feedback/adaptive_feedback.h>
#include <zmk_runtime_config/runtime_config.h>

#define BRIGHTNESS_KEY "argb/brt"
#define PREVIOUS_KEY "argb/prevbrt"

static int led_toggle_init(const struct device *dev) {

    int32_t default_brightness =
        CONFIG_ZMK_ADAPTIVE_FEEDBACK_BRIGHTNESS;

    if (default_brightness < 1) {
        default_brightness = 50;
    }

    int ret = zrc_register(
        PREVIOUS_KEY, default_brightness, 1, 100);

    return ret == -EALREADY ? 0 : ret;
}

static int led_toggle_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    if (!zrc_ready() || !zrc_exists(BRIGHTNESS_KEY)) {
        return -EAGAIN;
    }

    int32_t brightness = zrc_get(BRIGHTNESS_KEY);
    int ret;

    if (brightness > 0 && zaf_is_on()) {
        /* Remember the current brightness before switching off. */
        ret = zrc_set(PREVIOUS_KEY, brightness);

        if (ret < 0) {
            return ret;
        }

        ret = zrc_set(BRIGHTNESS_KEY, 0);

    } else {
        /* Restore the previously selected brightness. */
        if (brightness == 0) {
            int32_t previous = zrc_get(PREVIOUS_KEY);

            if (previous < 1 || previous > 100) {
                previous = 50;
            }

            ret = zrc_set(BRIGHTNESS_KEY, previous);

            if (ret < 0) {
                return ret;
            }
        }

        ret = zaf_is_on() ? 0 : zaf_on();
    }

    return ret < 0 ? ret : ZMK_BEHAVIOR_OPAQUE;
}

static int led_toggle_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api led_toggle_api = {
    .binding_pressed = led_toggle_pressed,
    .binding_released = led_toggle_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define LED_TOGGLE_INST(n) \
    BEHAVIOR_DT_INST_DEFINE(n, led_toggle_init, NULL, NULL, NULL, \
        POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &led_toggle_api);

DT_INST_FOREACH_STATUS_OKAY(LED_TOGGLE_INST)
