/* This board has 15 rows, one column, identity position transform.
 * Watch debounced edges before hold-tap can buffer or replay them.
 * Never suppress a key-up needed by an already dispatched binding. */
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
static const uint8_t tb_owner[] = {0, 9, 15, 2, 1, 14, 13, 12, 11};
static atomic_t tb_down;
static atomic_t tb_live;
static struct k_spinlock tb_guard_lock;
static uint32_t tb_start[4];
static const uint8_t tb_protected[] = {9, 12, 13, 14};
static uint8_t tb_armed;

void tb_layer_edge(unsigned int layer, bool state);
bool tb_layer_live(unsigned int layer);
bool tb_take_hold(unsigned int button);

static void tb_scan(unsigned int row, bool pressed) {
    if (row >= 15) return;
    k_spinlock_key_t key = k_spin_lock(&tb_guard_lock);
    if (pressed && atomic_test_bit(&tb_down, row)) {
        k_spin_unlock(&tb_guard_lock, key);
        return;
    }
    if (pressed) {
        atomic_set_bit(&tb_down, row);
    } else {
        atomic_clear_bit(&tb_down, row);
        for (unsigned int i = 1; i < ARRAY_SIZE(tb_owner); i++) {
            if (tb_owner[i] == row + 1) atomic_clear_bit(&tb_live, i);
        }
        if (row == 14) tb_armed = 0;
    }
    for (unsigned int i = 0; i < ARRAY_SIZE(tb_protected); i++) {
        if (row + 1 != tb_protected[i]) continue;
        tb_armed &= ~BIT(i);
        if (pressed && atomic_test_bit(&tb_live, 2)) {
            tb_start[i] = k_uptime_get_32();
            tb_armed |= BIT(i);
        }
    }
    k_spin_unlock(&tb_guard_lock, key);
}

void tb_layer_edge(unsigned int layer, bool state) {
    if (!layer || layer >= ARRAY_SIZE(tb_owner)) return;
    k_spinlock_key_t key = k_spin_lock(&tb_guard_lock);
    if (state && atomic_test_bit(&tb_down, tb_owner[layer] - 1)) {
        atomic_set_bit(&tb_live, layer);
    } else {
        atomic_clear_bit(&tb_live, layer);
        if (layer == 2) tb_armed = 0;
    }
    k_spin_unlock(&tb_guard_lock, key);
}

bool tb_layer_live(unsigned int layer) {
    return !layer || layer >= ARRAY_SIZE(tb_owner) || atomic_test_bit(&tb_live, layer);
}

bool tb_take_hold(unsigned int button) {
    bool ok = false;
    k_spinlock_key_t key = k_spin_lock(&tb_guard_lock);
    for (unsigned int i = 0; i < ARRAY_SIZE(tb_protected); i++) {
        if (button != tb_protected[i]) continue;
        ok = (tb_armed & BIT(i)) && atomic_test_bit(&tb_live, 2) &&
             atomic_test_bit(&tb_down, 14) && atomic_test_bit(&tb_down, button - 1) &&
             (uint32_t)(k_uptime_get_32() - tb_start[i]) >= 2000U;
        tb_armed &= ~BIT(i);
        break;
    }
    k_spin_unlock(&tb_guard_lock, key);
    return ok;
}
