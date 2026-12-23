#include <zmk/ble.h>
#include <zephyr/sys/util.h>
#include <string.h>
#include <stdint.h>
#include <drivers/behavior_rate_limit_runtime.h>
#include <zephyr/sys/atomic.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/activity_state_changed.h>

#define TB_LIMITER DEVICE_DT_GET(DT_NODELABEL(zip_ble_report_rate_limit))
#define TB_RATE_FRAME 2

/* Only the input thread touches the accumulated movement. The workqueue
 * posts a private wake event and never accesses the HID report. */
static atomic_t tb_epoch;
static struct {
    atomic_val_t epoch;
    int32_t x, y, h, v;
    uint32_t sent;
    uint8_t profile;
    bool started;
} tb_frame;

void tb_motion_invalidate(void);
void tb_motion_invalidate(void) { atomic_inc(&tb_epoch); }

static int tb_route_change(const zmk_event_t *eh) {
    tb_motion_invalidate();
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(tb_route, tb_route_change);
ZMK_SUBSCRIPTION(tb_route, zmk_endpoint_changed);
ZMK_SUBSCRIPTION(tb_route, zmk_ble_active_profile_changed);
ZMK_SUBSCRIPTION(tb_route, zmk_layer_state_changed);
ZMK_SUBSCRIPTION(tb_route, zmk_activity_state_changed);

static void tb_wake(struct k_work *work) {
    /* Use the limiter as the event source. It is not a sensor. */
    if (input_report(TB_LIMITER, INPUT_EV_REL, INPUT_REL_X, 0, true, K_NO_WAIT) < 0) {
        tb_motion_invalidate();
        LOG_ERR("Rate wake queue full");
    }
}
static K_WORK_DELAYABLE_DEFINE(tb_tail, tb_wake);

static void tb_deliver(void) {
    if (!(tb_frame.x || tb_frame.y || tb_frame.h || tb_frame.v)) return;
    const struct zmk_endpoint_instance ep = zmk_endpoints_selected();
    if (ep.transport != ZMK_TRANSPORT_BLE || ep.ble.profile_index != tb_frame.profile ||
        zmk_ble_radio_yielded() || tb_frame.epoch != atomic_get(&tb_epoch)) {
        memset(&tb_frame, 0, sizeof(tb_frame));
        return;
    }
    const uint32_t now = k_uptime_get_32();
    const uint32_t elapsed = now - tb_frame.sent;
    const uint8_t delay = behavior_rate_limit_get_current_ms();
    if (tb_frame.started && elapsed < delay &&
        k_work_schedule(&tb_tail, K_MSEC(delay - elapsed)) >= 0) return;
    if (tb_frame.epoch != atomic_get(&tb_epoch)) return;
    zmk_hid_mouse_movement_set(tb_frame.x, tb_frame.y);
    zmk_hid_mouse_scroll_set(tb_frame.h, tb_frame.v);
    zmk_endpoints_send_mouse_report();
    zmk_hid_mouse_scroll_set(0, 0);
    zmk_hid_mouse_movement_set(0, 0);
    tb_frame.x = tb_frame.y = tb_frame.h = tb_frame.v = 0;
    tb_frame.sent = now;
    tb_frame.started = true;
}

static void tb_tail_event(struct input_event *evt) { tb_deliver(); }
INPUT_CALLBACK_DEFINE(TB_LIMITER, tb_tail_event);

static void tb_rate_frame(struct input_listener_data *data) {
    const atomic_val_t epoch = atomic_get(&tb_epoch);
    const struct zmk_endpoint_instance ep = zmk_endpoints_selected();
    if (ep.transport == ZMK_TRANSPORT_BLE && !zmk_ble_radio_yielded()) {
        if (tb_frame.epoch != epoch || tb_frame.profile != ep.ble.profile_index) {
            memset(&tb_frame, 0, sizeof(tb_frame));
            tb_frame.profile = ep.ble.profile_index;
            tb_frame.epoch = epoch;
        }
#define TB_ADD(dst, src) tb_frame.dst = CLAMP(tb_frame.dst + data->mouse.src.value, INT16_MIN, INT16_MAX)
        TB_ADD(x, data.x);
        TB_ADD(y, data.y);
        TB_ADD(h, wheel_data.x);
        TB_ADD(v, wheel_data.y);
#undef TB_ADD
        tb_deliver();
    }
    memset(&data->mouse, 0, sizeof(data->mouse));
}
