#include "alarm_tab.h"

bool alarm_set(alarm_tab_t *t, uint8_t id, int64_t at_ms)
{
    if (id >= ALARM_N) {
        return false;
    }
    t->at[id] = at_ms > 0 ? at_ms : 0;
    return true;
}

static int earliest(const alarm_tab_t *t)
{
    int best = -1;
    for (int i = 0; i < ALARM_N; i++) {
        if (t->at[i] != 0 && (best < 0 || t->at[i] < t->at[best])) {
            best = i;
        }
    }
    return best;
}

int64_t alarm_next(const alarm_tab_t *t)
{
    const int i = earliest(t);
    return i < 0 ? 0 : t->at[i];
}

int alarm_take_due(alarm_tab_t *t, int64_t now_ms)
{
    const int i = earliest(t);
    if (i < 0 || t->at[i] > now_ms) {
        return -1;
    }
    t->at[i] = 0;
    return i;
}
