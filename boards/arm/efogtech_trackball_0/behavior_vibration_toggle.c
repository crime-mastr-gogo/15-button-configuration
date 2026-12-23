#define DT_DRV_COMPAT zmk_behavior_vibration_toggle

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zmk_adaptive_feedback/adaptive_feedback.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define VIBRATION_SETTINGS_KEY "trackball_vibration/enabled"

#define GATE_NODE DT_NODELABEL(vibration_gate)

static const struct gpio_dt_spec motor =
    GPIO_DT_SPEC_GET(GATE_NODE, motor_gpios);

static bool enabled = true;
static bool requested = false;
static struct k_spinlock gate_lock;

static const struct gpio_driver_config gate_config = {
    .port_pin_mask = BIT(0),
};

static struct gpio_driver_data gate_data;

static int gate_write(bool value) {
    k_spinlock_key_t key = k_spin_lock(&gate_lock);
    requested = value;
    int ret = gpio_pin_set_dt(&motor, enabled && requested);
    k_spin_unlock(&gate_lock, key);
    return ret;
}

static int gate_init(const struct device *dev) {
    if (!device_is_ready(motor.port)) {
        return -ENODEV;
    }

    return gpio_pin_configure_dt(&motor, GPIO_OUTPUT_INACTIVE);
}

static int gate_pin_configure(
    const struct device *dev, gpio_pin_t pin,
    gpio_flags_t flags) {

    if (pin != 0 || !(flags & GPIO_OUTPUT)) {
        return -ENOTSUP;
    }

    if (flags & GPIO_OUTPUT_INIT_HIGH) {
        return gate_write(true);
    }

    if (flags & GPIO_OUTPUT_INIT_LOW) {
        return gate_write(false);
    }

    return 0;
}

static int gate_get(
    const struct device *dev, gpio_port_value_t *value) {

    k_spinlock_key_t key = k_spin_lock(&gate_lock);
    *value = (enabled && requested) ? 1 : 0;
    k_spin_unlock(&gate_lock, key);
    return 0;
}

static int gate_set_masked(
    const struct device *dev, gpio_port_pins_t mask,
    gpio_port_value_t value) {

    return (mask & 1) ? gate_write(value & 1) : 0;
}

static int gate_set_bits(
    const struct device *dev, gpio_port_pins_t pins) {

    return (pins & 1) ? gate_write(true) : 0;
}

static int gate_clear_bits(
    const struct device *dev, gpio_port_pins_t pins) {

    return (pins & 1) ? gate_write(false) : 0;
}

static int gate_toggle_bits(
    const struct device *dev, gpio_port_pins_t pins) {

    if (!(pins & 1)) {
        return 0;
    }

    k_spinlock_key_t key = k_spin_lock(&gate_lock);
    requested = !requested;
    int ret = gpio_pin_set_dt(&motor, enabled && requested);
    k_spin_unlock(&gate_lock, key);
    return ret;
}

static const struct gpio_driver_api gate_api = {
    .pin_configure = gate_pin_configure,
    .port_get_raw = gate_get,
    .port_set_masked_raw = gate_set_masked,
    .port_set_bits_raw = gate_set_bits,
    .port_clear_bits_raw = gate_clear_bits,
    .port_toggle_bits = gate_toggle_bits,
};

DEVICE_DT_DEFINE(
    GATE_NODE, gate_init, NULL, &gate_data, &gate_config,
    POST_KERNEL, CONFIG_GPIO_INIT_PRIORITY, &gate_api
);

static atomic_t vibration_transition_pending = ATOMIC_INIT(0);
static bool turn_off_after_transition;

static int gate_set_enabled(bool value) {
    k_spinlock_key_t key = k_spin_lock(&gate_lock);

    int ret = gpio_pin_set_dt(&motor, 0);

    if (ret == 0) {
        enabled = value;
        requested = false;
    }

    k_spin_unlock(&gate_lock, key);

    return ret;
}


/* Default to enabled until a stored preference is loaded. */
static uint8_t saved_vibration_enabled = 1;

static int vibration_settings_set(
    const char *name,
    size_t len,
    settings_read_cb read_cb,
    void *cb_arg) {

    uint8_t value;

    if (strcmp(name, "enabled") != 0) {
        return -ENOENT;
    }

    if (len != sizeof(value)) {
        return -EINVAL;
    }

    int ret = read_cb(cb_arg, &value, sizeof(value));

    if (ret < 0) {
        return ret;
    }

    if (ret != sizeof(value) || value > 1) {
        return -EINVAL;
    }

    saved_vibration_enabled = value;

    return 0;
}

static int vibration_settings_commit(void) {
    bool restore_enabled = saved_vibration_enabled != 0;

    int ret = gate_set_enabled(restore_enabled);

    if (ret < 0) {
        return ret;
    }

    zaf_feedback_set_enabled(restore_enabled);

    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(
    trackball_vibration,
    "trackball_vibration",
    NULL,
    vibration_settings_set,
    vibration_settings_commit,
    NULL
);

static void save_vibration_preference(void) {
    uint8_t value = enabled ? 1 : 0;

    /* Do not save if the preference has not changed. */
    if (value == saved_vibration_enabled) {
        return;
    }

    int ret = settings_save_one(
        VIBRATION_SETTINGS_KEY,
        &value,
        sizeof(value)
    );

    if (ret < 0) {
        LOG_ERR("Vibration preference save failed: %d", ret);
        return;
    }

    saved_vibration_enabled = value;
}

static void vibration_transition_finish(void) {
    if (turn_off_after_transition) {
        if (gate_set_enabled(false) == 0) {
            zaf_feedback_set_enabled(false);
        }
    }

    /* Store the final preference after confirmation. */
    save_vibration_preference();

    atomic_clear(&vibration_transition_pending);
}

static int64_t vibration_deadline;

static void finish_interrupted_vibration(void) {
    zaf_feedback_set_enabled(false);
    if (!turn_off_after_transition) {
        zaf_feedback_set_enabled(true);
    }
    vibration_transition_finish();
}

static void vibration_transition_complete(struct k_work *work) {
    if (zaf_feedback_protected_active()) {
        if (k_uptime_get() >= vibration_deadline ||
            k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(10)) < 0) {
            finish_interrupted_vibration();
        }
        return;
    }
    vibration_transition_finish();
}

K_WORK_DELAYABLE_DEFINE(
    vibration_transition_work,
    vibration_transition_complete
);

static int vibration_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    if (zaf_feedback_protected_active() ||
        !atomic_cas(&vibration_transition_pending, 0, 1)) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    static const uint16_t ascending[] = {
        75, 100, 100, 100, 150, 100, 200
    };

    static const uint16_t descending[] = {
        200, 100, 150, 100, 100, 100, 75
    };

    const bool turning_on = !enabled;

    turn_off_after_transition = !turning_on;

    if (turning_on) {
        int ret = gate_set_enabled(true);

        if (ret < 0) {
            atomic_clear(&vibration_transition_pending);
            return ret;
        }

        zaf_feedback_set_enabled(true);
    }

    int duration = zaf_feedback_play(
        turning_on ? ascending : descending,
        7,
        true
    );

    if (duration < 0) {
        if (turning_on) {
            zaf_feedback_set_enabled(false);
            (void)gate_set_enabled(false);
        }

        atomic_clear(&vibration_transition_pending);
        return duration;
    }

    if (duration == 0) {
        vibration_transition_finish();
        return ZMK_BEHAVIOR_OPAQUE;
    }

    vibration_deadline = k_uptime_get() + duration + 1000;
    int ret = k_work_reschedule(
        &vibration_transition_work,
        K_MSEC(duration)
    );

    if (ret < 0) {
        finish_interrupted_vibration();
        return ret;
    }

    return ZMK_BEHAVIOR_OPAQUE;
}

static int vibration_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api vibration_api = {
    .binding_pressed = vibration_pressed,
    .binding_released = vibration_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define VIBRATION_INST(n) \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, \
        POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &vibration_api);

DT_INST_FOREACH_STATUS_OKAY(VIBRATION_INST)
