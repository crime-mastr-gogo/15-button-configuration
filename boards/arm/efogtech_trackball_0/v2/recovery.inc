/* One delayed verification per profile change. Retry failures only.
 * The radio is shared. Never reset a bond, disconnect a host, or force
 * a restart of a running advertisement to make a client reconnect. */
static atomic_t tb_retry_ticket;
static void tb_retry_adv(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tb_adv_work, tb_retry_adv);

static void tb_adv_cancel(void) {
    atomic_set(&tb_retry_ticket, 0);
    k_work_cancel_delayable(&tb_adv_work);
}

static void tb_adv_request(void) {
    if (active_profile == ZMK_BLE_PROFILE_COUNT - 1) {
        tb_adv_cancel();
        return;
    }
    atomic_set(&tb_retry_ticket, (active_profile << 8) | 3);
    if (k_work_reschedule(&tb_adv_work, K_MSEC(350)) < 0) {
        LOG_ERR("Cannot schedule Bluetooth check");
    }
}

static void tb_retry_adv(struct k_work *work) {
    atomic_val_t ticket = atomic_get(&tb_retry_ticket);
    const uint8_t left = ticket & 255;
    if (!left || (ticket >> 8) != active_profile ||
        !atomic_cas(&tb_retry_ticket, ticket, ticket - 1)) return;
    if (zmk_ble_active_profile_is_connected()) return;
    int err = -EBUSY;
    if (!zmk_ble_radio_yielded() && (ticket >> 8) == active_profile &&
        atomic_get(&tb_retry_ticket) == ticket - 1) {
        /* A cached CONN flag can outlive a temporary advertising session.
         * An already running session is fine. Do not stop it. */
        err = adv_start(ZMK_ADV_CONN_NAME);
        if (!err || err == -EALREADY) {
            if (!zmk_ble_radio_yielded() && !zmk_ble_active_profile_is_connected() &&
                (ticket >> 8) == active_profile &&
                atomic_get(&tb_retry_ticket) == ticket - 1) {
                advertising_status = ZMK_ADV_CONN;
            }
            return;
        }
    }
    if (atomic_get(&tb_retry_ticket) != ticket - 1) return;
    if (left > 1) {
        if (k_work_reschedule(&tb_adv_work, K_MSEC(left == 3 ? 750 : 1500)) >= 0) return;
    }
    LOG_ERR("Bluetooth recovery stopped (%d)", err);
}
