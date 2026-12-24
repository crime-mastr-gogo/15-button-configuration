#define DT_DRV_COMPAT zmk_behavior_drag_lock

#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zmk/ble.h>
#include <zmk/usb.h>
#include <zmk/hid.h>
#include <zmk/endpoints.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <dt-bindings/zmk/pointing.h>
#include "trackball_led_feedback.h"
#include "trackball_drag_lock.h"

enum { TRACKBALL_FINE_CURSOR_LAYER = 4 };

struct drag_lock_data {
    bool active;
    struct zmk_behavior_binding_event press_event;
    uint32_t warning_due_ms;
};

K_MUTEX_DEFINE(trackball_drag_lock_mutex);

#define DRAG_WARNING_DELAY_MS  10000U
#define DRAG_WARNING_PERIOD_MS  1000U

static void drag_lock_warning_handler(struct k_work *work);

K_WORK_DELAYABLE_DEFINE(
    trackball_drag_lock_warning_work,
    drag_lock_warning_handler
);

/* Called with the drag-lock mutex held. */
static void drag_lock_warning_start(
    struct drag_lock_data *data
) {
    data->warning_due_ms =
        k_uptime_get_32() + DRAG_WARNING_DELAY_MS;

    (void)k_work_reschedule(
        &trackball_drag_lock_warning_work,
        K_MSEC(DRAG_WARNING_DELAY_MS)
    );
}

/* Called with the drag-lock mutex held. */
static void drag_lock_warning_stop(void) {
    (void)k_work_cancel_delayable(
        &trackball_drag_lock_warning_work
    );

    zaf_drag_lock_warning(false);
}

static void drag_lock_warning_handler(
    struct k_work *work
) {
    const struct device *dev =
        DEVICE_DT_GET(DT_NODELABEL(drag_lock));

    if (!device_is_ready(dev)) {
        return;
    }

    struct drag_lock_data *data = dev->data;

    /* Never block the system workqueue waiting for the mutex. */
    if (k_mutex_lock(
            &trackball_drag_lock_mutex,
            K_NO_WAIT
        ) != 0) {

        (void)k_work_reschedule(
            &trackball_drag_lock_warning_work,
            K_MSEC(20)
        );

        return;
    }

    if (data->active) {
        const uint32_t now = k_uptime_get_32();

        int32_t remaining =
            (int32_t)(data->warning_due_ms - now);

        if (remaining <= 0) {
            zaf_drag_lock_warning(true);

            data->warning_due_ms =
                now + DRAG_WARNING_PERIOD_MS;

            remaining = DRAG_WARNING_PERIOD_MS;
        }

        (void)k_work_reschedule(
            &trackball_drag_lock_warning_work,
            K_MSEC(remaining)
        );
    }

    k_mutex_unlock(&trackball_drag_lock_mutex);
}

static const struct zmk_behavior_binding left_click = {
    .behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(mkp)),
    .param1 = LCLK,
    .param2 = 0,
};


/* Do not latch a software mouse button without a usable endpoint. */
static bool drag_lock_endpoint_available(void) {
    const struct zmk_endpoint_instance ep =
        zmk_endpoints_selected();

    if (ep.transport == ZMK_TRANSPORT_USB) {
        return zmk_usb_is_hid_ready();
    }

    /* Preserve the existing dongle behaviour. */
    if (zmk_ble_radio_yielded()) {
        return true;
    }

    return zmk_ble_profile_is_connected(ep.ble.profile_index);
}

/* Release only the mouse-button press owned by Drag Lock. */
int trackball_drag_lock_cancel(void) {
    const struct device *dev =
        DEVICE_DT_GET(DT_NODELABEL(drag_lock));

    if (!device_is_ready(dev)) {
        return -ENODEV;
    }

    int ret = 0;
    struct drag_lock_data *data = dev->data;

    k_mutex_lock(&trackball_drag_lock_mutex, K_FOREVER);

    if (data->active) {
        struct zmk_behavior_binding_event event =
            data->press_event;

        event.timestamp = k_uptime_get();

        ret = zmk_behavior_invoke_binding(
            &left_click, event, false
        );

        if (ret >= 0) {
            data->active = false;
            drag_lock_warning_stop();
        }
    }

    k_mutex_unlock(&trackball_drag_lock_mutex);
    return ret;
}

static int drag_lock_event_listener(const zmk_event_t *eh) {
    const struct zmk_layer_state_changed *layer =
        as_zmk_layer_state_changed(eh);

    /* Preserve precision dragging. Returning to default is not a new hold. */
    if (layer && layer->state && layer->layer != 0 &&
        layer->layer != TRACKBALL_FINE_CURSOR_LAYER) {

        (void)trackball_drag_lock_cancel();
        return ZMK_EV_EVENT_BUBBLE;
    }

    const struct zmk_activity_state_changed *activity =
        as_zmk_activity_state_changed(eh);

    if (activity && activity->state != ZMK_ACTIVITY_ACTIVE) {
        (void)trackball_drag_lock_cancel();
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (as_zmk_endpoint_changed(eh)) {
        (void)trackball_drag_lock_cancel();
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (as_zmk_ble_active_profile_changed(eh)) {
        const struct zmk_endpoint_instance ep =
            zmk_endpoints_selected();

        if (ep.transport == ZMK_TRANSPORT_BLE &&
            !zmk_ble_radio_yielded() &&
            !zmk_ble_profile_is_connected(ep.ble.profile_index)) {

            (void)trackball_drag_lock_cancel();
        }
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(trackball_drag_lock, drag_lock_event_listener);

ZMK_SUBSCRIPTION(trackball_drag_lock, zmk_layer_state_changed);
ZMK_SUBSCRIPTION(trackball_drag_lock, zmk_activity_state_changed);
ZMK_SUBSCRIPTION(trackball_drag_lock, zmk_endpoint_changed);
ZMK_SUBSCRIPTION(trackball_drag_lock, zmk_ble_active_profile_changed);

/*
 * ZMK clears the local mouse report during endpoint changes,
 * but does not explicitly transmit that cleared mouse report.
 *
 * Send the released report to the old endpoint whenever
 * that endpoint remains reachable.
 */
void __real_zmk_hid_mouse_clear(void);

void __wrap_zmk_hid_mouse_clear(void) {
    /*
     * Clear all mouse button and movement fields.
     * Keep native mouse-button ownership intact.
     */
    __real_zmk_hid_mouse_clear();

    const struct zmk_endpoint_instance ep =
        zmk_endpoints_selected();

    /*
     * Send the cleared report to the previous endpoint
     * whenever that endpoint remains reachable.
     *
     * Applies to all mouse buttons, not only drag lock.
     */
    if (ep.transport == ZMK_TRANSPORT_USB) {
        if (zmk_usb_is_hid_ready()) {
            (void)zmk_endpoints_send_mouse_report();
        }
    } else if (!zmk_ble_radio_yielded() &&
               ep.ble.profile_index ==
                   zmk_ble_active_profile_index() &&
               zmk_ble_profile_is_connected(
                   ep.ble.profile_index)) {

        (void)zmk_endpoints_send_mouse_report();
    }
}

static int drag_lock_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event) {

    const struct device *dev =
        zmk_behavior_get_binding(binding->behavior_dev);

    struct drag_lock_data *data = dev->data;

    k_mutex_lock(&trackball_drag_lock_mutex, K_FOREVER);

    bool next_state = !data->active;

    if (next_state && !drag_lock_endpoint_available()) {
        k_mutex_unlock(&trackball_drag_lock_mutex);
        return ZMK_BEHAVIOR_OPAQUE;
    }

    struct zmk_behavior_binding_event click_event =
        next_state ? event : data->press_event;

    click_event.timestamp = k_uptime_get();

    int ret = zmk_behavior_invoke_binding(
        &left_click, click_event, next_state
    );

    if (ret < 0) {
        k_mutex_unlock(&trackball_drag_lock_mutex);
        return ret;
    }

    if (next_state) {
        data->press_event = event;
    }

    data->active = next_state;

    if (next_state) {
        drag_lock_warning_start(data);
    } else {
        drag_lock_warning_stop();
    }

    k_mutex_unlock(&trackball_drag_lock_mutex);

    static const struct zaf_report_step steps[] = {
        {.color = {255, 153, 0}, .duration_ms = 100},
        {.color = {0, 0, 0}, .duration_ms = 100},
        {.color = {255, 153, 0}, .duration_ms = 100},
    };

    static const uint16_t vibration[] = {75, 125, 75};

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
