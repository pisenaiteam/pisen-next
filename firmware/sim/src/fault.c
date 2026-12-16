/* fault.c —— 故障表。一处记，自检的测量值和真功能都来这里查，所以「自检说坏了」和「功能真坏了」对得上。 */
#include "sim.h"
#include <string.h>

const char *const sim_part_name[SIM_P_COUNT] = {
    "mic1", "mic2", "mic3", "mic4", "spk", "sd", "flash", "touch", "panel", "nfc", "c6", "ble", "wifi", "batt", "temp", "motor", "led",
    "key_left", "key_right", "key_ai",
};
const char *const sim_fmode_name[SIM_F_COUNT] = { "none", "dead", "weak", "noisy", "slow", "flaky", "full" };

static atomic_int s_mode[SIM_P_COUNT], s_ms[SIM_P_COUNT];
static atomic_uint s_n[SIM_P_COUNT];

sim_fmode_t sim_fault(sim_part_t p) { return (sim_fmode_t)atomic_load(&s_mode[p]); }
int  sim_fault_ms(sim_part_t p) { return atomic_load(&s_ms[p]); }
bool sim_flaky(sim_part_t p) { return sim_fault(p) == SIM_F_FLAKY && atomic_fetch_add(&s_n[p], 1) % 3 == 2; }

const char *sim_fault_set(const char *part, const char *mode, int ms)
{
    int p = 0, m = 0;
    while (p < SIM_P_COUNT && strcmp(part, sim_part_name[p])) p++;
    while (m < SIM_F_COUNT && strcmp(mode, sim_fmode_name[m])) m++;
    if (p == SIM_P_COUNT) return "没有这个部件，能填的见 docs/09";
    if (m == SIM_F_COUNT) return "没有这种坏法：none dead weak noisy slow flaky，sd 还有 full";
    if (m == SIM_F_FULL && p != SIM_P_SD) return "只有 sd 能 full";
    atomic_store(&s_ms[p], ms > 0 ? ms : 300);
    atomic_store(&s_n[p], 0);
    atomic_store(&s_mode[p], m);
    sim_log(PN_LOG_W, "sim", "故障：%s → %s", part, mode);
    sim_touch();
    return NULL;
}

void sim_fault_clear(void)
{
    for (int p = 0; p < SIM_P_COUNT; p++) atomic_store(&s_mode[p], SIM_F_NONE);
    sim_log(PN_LOG_I, "sim", "故障全部清掉");
    sim_touch();
}

void sim_fault_save(cJSON *w)                                       /* 坏了的东西重启一下还是坏的 */
{
    cJSON *o = cJSON_AddObjectToObject(w, "faults");
    for (int p = 0; p < SIM_P_COUNT; p++) if (sim_fault((sim_part_t)p)) cJSON_AddNumberToObject(o, sim_part_name[p], atomic_load(&s_ms[p]) * SIM_F_COUNT + sim_fault((sim_part_t)p));
}

void sim_fault_load(const cJSON *w)
{
    const cJSON *e, *o = cJSON_GetObjectItem(w, "faults");
    cJSON_ArrayForEach(e, o)
        for (int p = 0; p < SIM_P_COUNT; p++) if (!strcmp(e->string, sim_part_name[p])) { s_mode[p] = e->valueint % SIM_F_COUNT; s_ms[p] = e->valueint / SIM_F_COUNT; }
}

void sim_fault_state(cJSON *sim)
{
    cJSON *o = cJSON_AddObjectToObject(sim, "faults");
    for (int p = 0; p < SIM_P_COUNT; p++) if (sim_fault((sim_part_t)p)) cJSON_AddStringToObject(o, sim_part_name[p], sim_fmode_name[sim_fault((sim_part_t)p)]);
}
