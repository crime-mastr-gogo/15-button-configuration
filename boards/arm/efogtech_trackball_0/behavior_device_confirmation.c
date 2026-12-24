#define DT_DRV_COMPAT zmk_behavior_device_confirmation

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/reboot.h>
#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/ble.h>
#include <zmk/pm.h>

#include "trackball_led_feedback.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct device_confirmation_config {
    uint8_t action;
};

static atomic_t action_pending = ATOMIC_INIT(0);

static uint8_t pending_action;
static int pending_profile;
static int64_t pending_deadline;

extern int tb_flush_led(void);
extern int tb_flush_rate(void);
extern int tb_flush_ble(void);


/* Verify that the Bluetooth stack has no remaining bonds. */
static void check_remaining_bond(
    const struct bt_bond_info *info,
    void *user_data) {

    bool *remaining = user_data;
    *remaining = true;
}

/* Clear Bluetooth data without erasing other device settings. */
/* Internal ZMK e324927d API. Recheck when updating the ZMK pin. */
extern int update_advertising(void);

static void clear_bluetooth_and_restart(void) {
    int ret;

    /* Stop advertising during bond cleanup. */
    (void)zmk_ble_adv_stop();

    /* Remove all bonds, including untracked or stale bonds. */
    ret = bt_unpair(BT_ID_DEFAULT, NULL);

    if (ret < 0) {
        LOG_ERR("Bluetooth unpair failed: %d", ret);
        goto recover_advertising;
    }

    /* Clear ZMK profile records and select the first BLE profile. */
    zmk_ble_clear_all_bonds();

    (void)zmk_ble_adv_stop();

    /* Verify that no Bluetooth bonds remain. */
    bool remaining = false;

    bt_foreach_bond(
        BT_ID_DEFAULT,
        check_remaining_bond,
        &remaining
    );

    if (remaining) {
        LOG_ERR("Bluetooth bonds remain after reset");
        goto recover_advertising;
    }

    /* Remove persistent Bluetooth profile records. */
    for (uint8_t i = 0; i < ZMK_BLE_PROFILE_COUNT; i++) {
        char key[24];

        if (!zmk_ble_profile_is_open(i)) {
            LOG_ERR("Bluetooth profile not cleared: %u", i);
            goto recover_advertising;
        }

        snprintf(key, sizeof(key), "ble/profiles/%u", i);

        ret = settings_delete(key);

        if (ret < 0 && ret != -ENOENT) {
            LOG_ERR("Bluetooth profile deletion failed: %d", ret);
            goto recover_advertising;
        }
    }

    /* Save profile selection before restarting.
     * The normal ZMK profile save is delayed.
     */
    const uint8_t first_profile = 0;

    ret = settings_save_one(
        "ble/active_profile",
        &first_profile,
        sizeof(first_profile)
    );

    if (ret < 0) {
        LOG_ERR("Bluetooth profile save failed: %d", ret);
        goto recover_advertising;
    }

    /* Restart with a clean Bluetooth stack. */
    sys_reboot(SYS_REBOOT_COLD);
    return;

recover_advertising:
    /* Re-evaluate advertising for the current connection and radio owner.
     * Do not repeat unpairing, select another host, or reboot on failure. */
    if (update_advertising() < 0) {
        LOG_ERR("Could not restore Bluetooth advertising after cleanup failure");
    }
}

static void run_confirmed_action(struct k_work *work) {
    if (k_uptime_get() >= pending_deadline) {
        LOG_ERR("Confirmation expired, action cancelled");
        atomic_clear(&action_pending);
        return;
    }
    if (zaf_feedback_protected_active()) {
        if (k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(10)) < 0) {
            atomic_clear(&action_pending);
        }
        return;
    }

    /* Finish delayed preference saves before soft-off or a reset.
     * The clear-all path writes its own profile selection. */
    if (pending_action == 0 || pending_action == 1) {
        int led = tb_flush_led();
        int rate = tb_flush_rate();
        int ble = pending_action == 0 ? tb_flush_ble() : 0;
        if (led < 0 || rate < 0 || ble < 0) {
            LOG_ERR("Settings save failed, action cancelled");
            atomic_clear(&action_pending);
            return;
        }
    }

    switch (pending_action) {
    case 0:
        zmk_pm_soft_off();
        break;

    case 1:
        clear_bluetooth_and_restart();
        break;

    case 2:
        /* Never accidentally clear a different selected profile. */
        if (zmk_ble_active_profile_index() == pending_profile) {
            zmk_ble_clear_bonds();
        } else {
            LOG_WRN("Profile changed during confirmation; clear cancelled");
        }
        break;
    }

    atomic_clear(&action_pending);
}

K_WORK_DELAYABLE_DEFINE(
    device_confirmation_work,
    run_confirmed_action
);

static int device_confirmation_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    const struct device *dev =
        zmk_behavior_get_binding(binding->behavior_dev);

    const struct device_confirmation_config *cfg = dev->config;

    extern bool tb_take_hold(unsigned int button);
    static const uint8_t buttons[] = {9, 12, 13};
    if (cfg->action >= ARRAY_SIZE(buttons) || !tb_take_hold(buttons[cfg->action])) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    if (zaf_feedback_protected_active() ||
        !atomic_cas(&action_pending, 0, 1)) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    pending_action = cfg->action;
    pending_profile = zmk_ble_active_profile_index();

    int duration;

    switch (cfg->action) {

    case 0: {
        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_RED,
            TRACKBALL_LED_RED,
            TRACKBALL_LED_RED
        };

        duration = trackball_led_pulses(
            colors, 3, 150, 150,
            ZAF_REPORT_FADE_NONE, true, 3, 150
        );
        break;
    }

    case 1: {
        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_YELLOW,
            TRACKBALL_LED_RED,
            TRACKBALL_LED_YELLOW,
            TRACKBALL_LED_RED
        };

        duration = trackball_led_pulses(
            colors, 4, 150, 150,
            ZAF_REPORT_FADE_NONE, true, 3, 150
        );
        break;
    }

    case 2: {
        const enum trackball_led_color colors[] = {
            TRACKBALL_LED_MAGENTA,
            TRACKBALL_LED_MAGENTA,
            TRACKBALL_LED_MAGENTA
        };

        duration = trackball_led_pulses(
            colors, 3, 100, 150,
            ZAF_REPORT_FADE_NONE, true, 3, 100
        );
        break;
    }

    default:
        atomic_clear(&action_pending);
        return -EINVAL;
    }

    if (duration < 0) {
        atomic_clear(&action_pending);
        return duration;
    }

    pending_deadline = k_uptime_get() + duration + 1000;
    int ret = k_work_reschedule(
        &device_confirmation_work,
        K_MSEC(duration)
    );

    if (ret < 0) {
        atomic_clear(&action_pending);
        return ret;
    }

    return ZMK_BEHAVIOR_OPAQUE;
}

static int device_confirmation_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api device_confirmation_api = {
    .binding_pressed = device_confirmation_pressed,
    .binding_released = device_confirmation_released,

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define DEVICE_CONFIRMATION_INST(n) \
    static const struct device_confirmation_config config_##n = { \
        .action = DT_INST_PROP(n, action), \
    }; \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &config_##n, \
        POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
        &device_confirmation_api);

DT_INST_FOREACH_STATUS_OKAY(DEVICE_CONFIRMATION_INST)
