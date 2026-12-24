"""Prepare build-only source copies for the pinned dependencies."""
import sys
from pathlib import Path

def edit(text,old,new):
    if text.count(old)!=1:
        raise SystemExit("V2 source check failed at "+repr(old[:60]))
    return text.replace(old,new,1)

def persistence(s, tag, fn, schedule, original, save):
    # Both the usual save and power-off run on the Zephyr system workqueue.
    # Consume a dirty bit, never synchronously wait for work on the same queue.
    s='#include <zephyr/sys/atomic.h>\n'+s
    head='static void '+fn+'(struct k_work *work) {'
    s=edit(s,head,'''
static atomic_t tb_TAG_dirty;
int tb_flush_TAG(void);
int tb_flush_TAG(void) {
    if (!atomic_cas(&tb_TAG_dirty, 1, 0)) {
        return 0;
    }'''.replace('TAG',tag))
    s=edit(s,original,save+'''
    if (rc < 0) {
        atomic_set(&tb_TAG_dirty, 1);
        LOG_ERR("TAG settings save failed: %d", rc);
    }
    return rc;
}

static void FN(struct k_work *work) {
    (void)tb_flush_TAG();'''.replace('TAG',tag).replace('FN',fn))
    return edit(s,schedule,'    atomic_set(&tb_'+tag+'_dirty, 1);\n'+schedule)

def feedback(s):
    s='#include <errno.h>\n'+s
    s=edit(s,'    if (zaf_tick_decrement(&zaf_state.usb_event_ticks)) {','''    /* Expire even when a higher priority indication hides the flash. */
    (void)zaf_tick_decrement(&zaf_state.no_endpoint_event_ticks);
    if (zaf_tick_decrement(&zaf_state.usb_event_ticks)) {''')
    s=edit(s,'    prev_no_ep = now_no_ep;', '''    if (!now_no_ep) {
        zaf_state.no_endpoint_event_ticks = UINT16_MAX;
    }
    prev_no_ep = now_no_ep;''')
    s=edit(s,'if (zaf_state.no_endpoint_event_ticks != 0xFFFF) {','''if (zaf_state.no_endpoint_event_ticks != 0xFFFF &&
        !zaf_state.usb_connected && !zaf_state.ble_connected &&
        zaf_state.flash_active) {''')
    s=edit(s,'            k_work_reschedule(&zaf_feedback_step_work, K_MSEC(dur));','''            if (k_work_reschedule(&zaf_feedback_step_work, K_MSEC(dur)) < 0) {
                zaf_feedback_pattern_idx = zaf_feedback_pattern_len;
                continue; /* use the normal motor-off path */
            }''')
    s=edit(s,'''        k_work_reschedule(
            &zaf_feedback_step_work,
            K_MSEC(zaf_config.feedback_delay_ms)
        );''','''        if (k_work_reschedule(&zaf_feedback_step_work,
                              K_MSEC(zaf_config.feedback_delay_ms)) < 0) {
            zaf_feedback_stop();
            return -EIO;
        }''')
    return persistence(s,'led','zaf_save_work_fn','    const int ret = k_work_reschedule(&zaf_save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));',
        '    settings_save_one("argb/state", &p, sizeof(p));',
        '    int rc = settings_save_one("argb/state", &p, sizeof(p));')

def bluetooth(s):
    return persistence(s,'ble','ble_save_profile_work','    return k_work_reschedule(&ble_save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));',
        '    settings_save_one("ble/active_profile", &active_profile, sizeof(active_profile));',
        '''    const uint8_t current = active_profile;
    int rc = settings_save_one("ble/active_profile", &current, sizeof(current));''')

def rate(s):
    a=s.index('    const int err = settings_save_one(ZIP_RRL_SETTINGS_PREFIX')
    b=s.index('\n}',a)
    s=persistence(s,'rate','zip_rrl_save_work_cb','    k_work_reschedule(&zip_rrl_save_work, K_MSEC(CONFIG_ZIP_RRL_SETTINGS_SAVE_DELAY));',s[a:b],'''    const uint8_t current = g_delay;
    int rc = settings_save_one(ZIP_RRL_SETTINGS_PREFIX, &current, sizeof(current));''')
    s=edit(s,'    g_delay = value;', '''    if (g_delay == value) return;
    g_delay = value;
    extern void tb_motion_invalidate(void);
    tb_motion_invalidate();''')
    return s

def listener(s):
    point='static int apply_config('
    s=edit(s,point,Path(__file__).with_name('motion.inc').read_text()+'\n'+point)
    s=edit(s,'        int ret = zmk_input_processor_handle_event(proc_e->dev, evt, proc_e->param1,','''        /* This board places the Bluetooth limiter last, after motion processing. */
        if (proc_e->dev == TB_LIMITER && p + 1 == cfg->processors_len &&
            evt->type == INPUT_EV_REL && behavior_rate_limit_get_current_ms() &&
            zmk_endpoints_selected().transport == ZMK_TRANSPORT_BLE &&
            !zmk_ble_radio_yielded()) {
            return TB_RATE_FRAME;
        }
        int ret = zmk_input_processor_handle_event(proc_e->dev, evt, proc_e->param1,''')
    return edit(s,'    if (evt->sync) {\n        if (data->mouse.wheel_data.mode', '''    if (evt->sync) {
        if (ret == TB_RATE_FRAME && !data->mouse.button_set && !data->mouse.button_clear) {
            tb_rate_frame(data);
            return;
        }
        if (data->mouse.wheel_data.mode''')

def scan(s):
    marker='static void zmk_physical_layout_kscan_callback(const struct device *dev, uint32_t row,'
    s=edit(s,marker,Path(__file__).with_name('guard.inc').read_text()+'\n'+marker)
    return edit(s,'    struct zmk_kscan_event ev = {','''    int32_t pos = zmk_matrix_transform_row_column_to_position(
        active->matrix_transform, row, column);
    if (pos >= 0) tb_scan((unsigned int)pos, pressed);
    struct zmk_kscan_event ev = {''')

def keys(s):
    marker='static inline int set_layer_state('
    s=edit(s,marker,'''extern bool tb_layer_live(unsigned int layer);
extern void tb_layer_edge(unsigned int layer, bool state);

'''+marker)
    s=edit(s,'        ret = raise_layer_state_changed(layer_id, state);','''        tb_layer_edge(layer_id, state);
        ret = raise_layer_state_changed(layer_id, state);''')
    s=edit(s,'    return zmk_keymap_layer_active_with_state(layer, _zmk_keymap_layer_state);',
           '''    return tb_layer_live(layer) &&
           zmk_keymap_layer_active_with_state(layer, _zmk_keymap_layer_state);''')
    return edit(s,'        zmk_keymap_active_behavior_layer[position] = _zmk_keymap_layer_state;', '''        /* Only filter new presses. Releases use the saved dispatch map. */
        zmk_keymap_layers_state_t held = _zmk_keymap_layer_state;
        for (unsigned int id = 1; id <= 8; id++) {
            if ((held & BIT(id)) && !tb_layer_live(id)) held &= ~BIT(id);
        }
        zmk_keymap_active_behavior_layer[position] = held;''')


def recover(s):
    s=bluetooth(s)
    marker='int zmk_ble_adv_stop(void) {'
    s=edit(s,marker,Path(__file__).with_name('recovery.inc').read_text()+'\n'+marker+'\n    tb_adv_cancel();')
    s=edit(s,'int update_advertising(void) {','static int tb_update_once(void) {')
    marker='static void update_advertising_callback('
    s=edit(s,marker,'''int update_advertising(void) {
    int err = tb_update_once();
    if (err && !zmk_ble_radio_yielded() && !zmk_ble_active_profile_is_connected()) {
        tb_adv_request();
    }
    return err;
}

'''+marker)
    s=edit(s,'''    ble_save_profile();

    update_advertising();

    raise_profile_changed_event();''','''    ble_save_profile();

    tb_adv_cancel();
    int adv_err = update_advertising();
    if (!adv_err && !zmk_ble_active_profile_is_connected()) tb_adv_request();
    if (adv_err) LOG_ERR("Profile %u advertising failed (%d)", index, adv_err);
    /* Selection succeeded even if advertising must be retried. */
    raise_profile_changed_event();''')
    return s

def dongle(s):
    s=edit(s,'static volatile bool esb_active;', '''static volatile bool esb_active;
static volatile bool tb_radio_transition;''')
    s=edit(s,'    return esb_active || zmk_ble_active_profile_index()', '    return tb_radio_transition || esb_active || zmk_ble_active_profile_index()')
    s=edit(s,'''        if (cmd == ESB_CMD_ACTIVATE || cmd == ESB_CMD_ACTIVATE_BOOT) {''','''        /* Every queued command is a wake-up. Drop obsolete transitions. */
        const bool want = zmk_ble_active_profile_index() == ZMK_BLE_PROFILE_COUNT - 1;
        if (want == esb_active) continue;
        if (want) {
            tb_radio_transition = true;
            if (zmk_ble_active_profile_index() != ZMK_BLE_PROFILE_COUNT - 1) {
                tb_radio_transition = false;
                extern int update_advertising(void);
                (void)update_advertising();
                continue;
            }
            if (cmd != ESB_CMD_ACTIVATE_BOOT) cmd = ESB_CMD_ACTIVATE;''')
    s=edit(s,'            esb_active = true;', '''            esb_active = true;
            tb_radio_transition = false;''')
    s=edit(s,'        } else if (cmd == ESB_CMD_DEACTIVATE) {','''        } else {
            tb_radio_transition = true;''')
    s=edit(s,'            zmk_ble_set_device_name((char *)CONFIG_BT_DEVICE_NAME);','''            tb_radio_transition = false;
            if (zmk_ble_set_device_name((char *)CONFIG_BT_DEVICE_NAME) < 0) {
                extern int update_advertising(void);
                (void)update_advertising();
            }''')
    a=s.index('    if (should_be_active && !esb_active) {')
    b=s.index('    return ZMK_EV_EVENT_BUBBLE;',a)
    return s[:a]+'''    /* A selection can change before the previous command has finished.
     * A full queue already contains a wake-up for the latest selection. */
    const int cmd = should_be_active ? ESB_CMD_ACTIVATE : ESB_CMD_DEACTIVATE;
    (void)k_msgq_put(&esb_ctrl_msgq, &cmd, K_NO_WAIT);

'''+s[b:]

def shell_adv(s):
    return edit(s,'''    LOG_DBG("adv timeout");
    adv_stop();''','''    LOG_DBG("adv timeout");
    if (!zmk_ble_radio_yielded()) {
        extern int update_advertising(void);
        (void)zmk_ble_adv_stop();
        (void)update_advertising();
    }''')



def sleep_probe(s):
    marker='static uint32_t activity_last_uptime;'
    s=edit(s,marker,marker+'''
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_SLEEP), "Deep sleep disabled");
BUILD_ASSERT(CONFIG_ZMK_IDLE_TIMEOUT == 300000 && CONFIG_ZMK_IDLE_SLEEP_TIMEOUT == 900000,
             "Unexpected effective idle or sleep time");

enum { TB_ARMED, TB_IDLE, TB_INPUT, TB_USB, TB_SUSPEND_ERROR, TB_ATTEMPT };
static atomic_t tb_flags;
static atomic_t tb_started;

unsigned int tb_probe_read(void);
unsigned int tb_probe_read(void) {
    uint32_t now = k_uptime_get_32();
    atomic_set(&tb_started, (atomic_val_t)now);
    atomic_val_t old = atomic_set(&tb_flags, BIT(TB_ARMED));
    if (!(old & BIT(TB_ARMED))) return now < 30000U ? 0 : 1;
    if (old & BIT(TB_SUSPEND_ERROR)) return 2;
    if (old & BIT(TB_USB)) return 3;
    if (old & BIT(TB_ATTEMPT)) return 4;
    if (old & BIT(TB_INPUT)) return 5;
    if (old & BIT(TB_IDLE)) return 6;
    return 7;
}
''')
    s=edit(s,'    activity_last_uptime = k_uptime_get();\n\n    return set_state', '''    uint32_t elapsed = k_uptime_get_32() - (uint32_t)atomic_get(&tb_started);
    /* Ignore the initial button releases and the final status request. */
    if (atomic_test_bit(&tb_flags, TB_ARMED) && elapsed >= 5000U && elapsed < 900000U)
        atomic_set_bit(&tb_flags, TB_INPUT);
    activity_last_uptime = k_uptime_get();

    return set_state''')
    s=edit(s,'    if (inactive_time > MAX_SLEEP_MS && !is_usb_power_present()) {','''    bool tb_due = inactive_time > MAX_SLEEP_MS;
    bool tb_blocked = tb_due && is_usb_power_present();
    if (tb_blocked) atomic_set_bit(&tb_flags, TB_USB);
    if (tb_due && !tb_blocked) {
        atomic_set_bit(&tb_flags, TB_ATTEMPT);''')
    s=edit(s,'            zmk_pm_resume_devices();','''            atomic_set_bit(&tb_flags, TB_SUSPEND_ERROR);
            zmk_pm_resume_devices();''')
    return edit(s,'            set_state(ZMK_ACTIVITY_IDLE);','''            atomic_set_bit(&tb_flags, TB_IDLE);
            set_state(ZMK_ACTIVITY_IDLE);''')

def main(root,out):
    out.mkdir(exist_ok=True,parents=True)
    for name,transform in [
        ('zmk/app/src/activity.c',sleep_probe),
        ('zmk-esb-endpoint/src/esb/esb_endpoint.c',dongle),
        ('zmk-ble-shell/src/behaviors/behavior_ble_shell_adv.c',shell_adv),
        ('zmk/app/src/physical_layouts.c',scan),
        ('zmk/app/src/keymap.c',keys),
        ('zmk/app/src/ble.c', recover),
        ('zmk/app/src/pointing/input_listener.c',listener),
        ('zmk-report-rate-limit/src/pointing/input_processor_report_rate_limit.c',rate),
        ('zmk-adaptive-feedback/src/adaptive_feedback.c',feedback)]:
        src=root/name
        dst=out/src.name
        body=transform(src.read_text())
        if not dst.exists() or dst.read_text()!=body:
            dst.write_text(body)
if __name__=='__main__':
    main(Path(sys.argv[1]),Path(sys.argv[2]))
