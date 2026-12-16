#include "bl_keys.h"

void bl_keys_init(bl_keys_t *s)
{
    /* 当成「一直按着、不出事件」起步：真按着的要等松手，没按着的过 50 ms 自然开始认 */
    for (int i = 0; i < PN_KEY_COUNT; i++) {
        s->k[i] = (bl_deb_t){ .down = true, .cand = true, .mute = true };
    }
}

int bl_keys_step(bl_keys_t *s, uint8_t down_mask, int64_t now_ms, bl_key_ev_t out[PN_KEY_COUNT])
{
    int n = 0;
    for (int i = 0; i < PN_KEY_COUNT; i++) {
        bl_deb_t *d = &s->k[i];
        const bool raw = (down_mask >> i) & 1u;
        if (raw == d->down) {
            d->cand = raw;
        } else if (raw != d->cand) {
            d->cand = raw;
            d->since_ms = now_ms;
        } else if (now_ms - d->since_ms >= (d->mute ? BL_KEY_ARM_MS : BL_KEY_STABLE_MS)) {
            d->down = raw;
            if (!d->mute) {
                out[n++] = (bl_key_ev_t){ .key = (pn_key_t)i, .down = raw, .t_ms = d->since_ms };
            }
            d->mute = false;
        }
    }
    return n;
}

bool bl_keys_settled(const bl_keys_t *s, uint8_t down_mask)
{
    for (int i = 0; i < PN_KEY_COUNT; i++) {
        if (s->k[i].down != (bool)((down_mask >> i) & 1u)) {
            return false;
        }
    }
    return true;
}

bool bl_keys_down(const bl_keys_t *s, pn_key_t k)
{
    return s->k[k].down && !s->k[k].mute;
}
