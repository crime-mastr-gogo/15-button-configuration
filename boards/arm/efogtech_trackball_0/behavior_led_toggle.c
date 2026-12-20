#define DT_DRV_COMPAT zmk_behavior_led_toggle

#include <stdint.h>
#include <errno.h>
#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk_adaptive_feedback/adaptive_feedback.h>
#include <zmk_runtime_config/runtime_config.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>
#include "trackball_led_feedback.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);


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

static atomic_t led_transition_pending = ATOMIC_INIT(0);
static bool led_turn_off_after_transition;

static void led_transition_complete(struct k_work *work) {
    if (led_turn_off_after_transition) {
        int ret = zrc_set(BRIGHTNESS_KEY, 0);

        if (ret < 0) {
            LOG_ERR("Failed to save LED off state: %d", ret);
        }
    }

    atomic_clear(&led_transition_pending);
}

K_WORK_DELAYABLE_DEFINE(
    led_transition_work,
    led_transition_complete
);

static int led_toggle_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    if (!zrc_ready() || !zrc_exists(BRIGHTNESS_KEY)) {
        return -EAGAIN;
    }

    /* Prevent overlapping LED toggle sequences. */
    if (!atomic_cas(&led_transition_pending, 0, 1)) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    int32_t brightness = zrc_get(BRIGHTNESS_KEY);
    bool turning_off = brightness > 0 && zaf_is_on();

    int ret = 0;
    int duration = 0;

    if (turning_off) {
        /* Remember the current maximum brightness. */
        ret = zrc_set(PREVIOUS_KEY, brightness);

        if (ret < 0) {
            goto done;
        }

        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_RED,
            TRACKBALL_LED_YELLOW,
            TRACKBALL_LED_RED,
            TRACKBALL_LED_YELLOW
        };

        /* Fade progressively from current brightness to zero. */
        duration = trackball_led_pulses(
            colors, 4, 200, 50,
            ZAF_REPORT_FADE_OUT, true, 0, 0
        );

    } else {
        /* Restore the previously selected maximum brightness. */
        if (brightness == 0) {
            int32_t previous = zrc_get(PREVIOUS_KEY);

            if (previous < 1 || previous > 100) {
                previous = 50;
            }

            ret = zrc_set(BRIGHTNESS_KEY, previous);

            if (ret < 0) {
                goto done;
            }
        }

        if (!zaf_is_on()) {
            ret = zaf_on();

            if (ret < 0) {
                goto done;
            }
        }

        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_GREEN,
            TRACKBALL_LED_BLUE,
            TRACKBALL_LED_GREEN,
            TRACKBALL_LED_BLUE
        };

        /* Fade progressively from zero to remembered brightness. */
        duration = trackball_led_pulses(
            colors, 4, 200, 50,
            ZAF_REPORT_FADE_IN, true, 0, 0
        );
    }

    if (duration < 0) {
        ret = duration;
        goto done;
    }

    if (duration == 0) {
        if (turning_off) {
            ret = zrc_set(BRIGHTNESS_KEY, 0);
        }

        goto done;
    }

    led_turn_off_after_transition = turning_off;

    ret = k_work_reschedule(
        &led_transition_work,
        K_MSEC(duration)
    );

    if (ret < 0) {
        goto done;
    }

    return ZMK_BEHAVIOR_OPAQUE;

done:
    atomic_clear(&led_transition_pending);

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
