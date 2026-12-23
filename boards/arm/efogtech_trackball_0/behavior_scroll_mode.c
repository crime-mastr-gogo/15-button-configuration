#define DT_DRV_COMPAT zmk_behavior_scroll_mode

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/endpoints.h>
#include <zmk/pointing/resolution_multipliers.h>
#include "trackball_status_report.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

extern void tb_motion_invalidate(void);

/* Standard scrolling is the first-time default. */
static atomic_t high_res = ATOMIC_INIT(0);

bool trackball_scroll_is_high_res(void) {
    return atomic_get(&high_res) != 0;
}

struct scroll_remainder {
    int32_t x;
    int32_t y;
    uint8_t quantum_x;
    uint8_t quantum_y;
};

static struct scroll_remainder remainders[ZMK_ENDPOINT_COUNT];
static struct k_spinlock scroll_lock;

/* Restore the last selected mode from flash. */
static int scroll_mode_settings_set(
    const char *name, size_t len,
    settings_read_cb read_cb, void *cb_arg) {

    uint8_t saved;

    if (strcmp(name, "high_res") != 0) {
        return -ENOENT;
    }

    if (len != sizeof(saved)) {
        return -EINVAL;
    }

    int ret = read_cb(cb_arg, &saved, sizeof(saved));

    if (ret < 0) {
        return ret;
    }

    if (ret != sizeof(saved) || saved > 1) {
        return -EINVAL;
    }

    atomic_set(&high_res, saved);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(
    scroll_mode, "scroll_mode", NULL,
    scroll_mode_settings_set, NULL, NULL);

/* Toggle and save the mode only when the button is pressed. */
static int scroll_mode_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    uint8_t next = !atomic_get(&high_res);

    int ret = settings_save_one(
        "scroll_mode/high_res", &next, sizeof(next));

    if (ret < 0) {
        LOG_ERR("Could not save scroll mode: %d", ret);
        return ret;
    }

    /* Drop fractional detents from the old mode on every endpoint. */
    k_spinlock_key_t mode_key = k_spin_lock(&scroll_lock);
    memset(remainders, 0, sizeof(remainders));
    atomic_set(&high_res, next);
    k_spin_unlock(&scroll_lock, mode_key);
    tb_motion_invalidate();

    (void)trackball_report_scroll_mode(next != 0);

    LOG_INF("Scroll mode: %s",
            next ? "High resolution" : "Standard");

    return ZMK_BEHAVIOR_OPAQUE;
}

static int scroll_mode_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

/* Preserve fractional scroll movement between reports. */
static int16_t convert_scroll(
    int16_t delta, int32_t *remainder,
    uint8_t *last_quantum, uint8_t quantum,
    bool smooth) {

    if (*last_quantum != quantum) {
        *remainder = 0;
        *last_quantum = quantum;
    }

    if (delta == 0) {
        return 0;
    }

    int32_t total = (int32_t)delta + *remainder;
    int32_t step = smooth ? 1 : quantum;

    int32_t units = CLAMP(
        total / step,
        INT16_MIN / step,
        INT16_MAX / step);

    int32_t output = units * step;

    *remainder = total - output;

    return (int16_t)output;
}

/* Intercept the final scroll report after acceleration. */
void __real_zmk_hid_mouse_scroll_set(
    int16_t hwheel, int16_t wheel);

void __wrap_zmk_hid_mouse_scroll_set(
    int16_t hwheel, int16_t wheel) {

    struct zmk_endpoint_instance endpoint =
        zmk_endpoints_selected();

    int index = zmk_endpoint_instance_to_index(endpoint);

    if (index < 0 || index >= ZMK_ENDPOINT_COUNT) {
        __real_zmk_hid_mouse_scroll_set(hwheel, wheel);
        return;
    }

    struct zmk_pointing_resolution_multipliers multiplier =
        zmk_pointing_resolution_multipliers_get_profile(endpoint);

    uint8_t quantum_x = multiplier.hor_wheel + 1;
    uint8_t quantum_y = multiplier.wheel + 1;

    k_spinlock_key_t key = k_spin_lock(&scroll_lock);

    struct scroll_remainder *r = &remainders[index];
    bool smooth = atomic_get(&high_res) != 0;

    int16_t x = convert_scroll(
        hwheel, &r->x, &r->quantum_x, quantum_x, smooth);

    int16_t y = convert_scroll(
        wheel, &r->y, &r->quantum_y, quantum_y, smooth);

    k_spin_unlock(&scroll_lock, key);

    __real_zmk_hid_mouse_scroll_set(x, y);
}

static const struct behavior_driver_api scroll_mode_api = {
    .binding_pressed = scroll_mode_pressed,
    .binding_released = scroll_mode_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define SCROLL_MODE_INST(n) \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, \
        POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &scroll_mode_api);

DT_INST_FOREACH_STATUS_OKAY(SCROLL_MODE_INST)
