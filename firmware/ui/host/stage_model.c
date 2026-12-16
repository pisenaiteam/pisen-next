/* 场景的默认数据。和显示器怎么接没关系，所以单独放：P4 上的测试工程（tools/p4）也用这一份 */
#include "stage.h"
#include <stdio.h>
#include <string.h>

#define SET(dst, text) snprintf((dst), sizeof(dst), "%s", (text))

void stage_model(pn_model_t *m)
{
    memset(m, 0, sizeof *m);
    SET(m->sys.clock, "14:05");
    SET(m->sys.date, "周四 11月26日");
    m->sys.batt = 82;
    m->sys.linked = m->sys.bound = m->sys.wifi_up = true;
    m->sys.screen = PN_SCR_ON;
    m->sys.bri = 70;
    m->sys.vol = 50;
    m->sys.inbox_n = 1;
    m->sys.caps = (1u << PN_CAP_COUNT) - 1;
    m->nav.page = PN_PG_HOME;
    m->nav.trans = PN_TR_FADE;
    m->home.sheet = PN_SHEET_MID;
}

void stage_bump(pn_model_t *m, uint32_t rev)
{
    uint32_t *r[] = { &m->rev, &m->onboard.rev, &m->pair.rev, &m->home.rev, &m->inbox.rev, &m->agenda.rev, &m->records.rev, &m->record.rev,
        &m->meet.rev, &m->rec.rev, &m->minutes.rev, &m->text.rev, &m->list.rev, &m->storage.rev, &m->diag.rev, &m->ota.rev, &m->badge.rev,
        &m->showcard.rev, &m->aod.rev, &m->notice.rev, &m->call.rev, &m->card.rev, &m->join.rev, &m->ride.rev, &m->price.rev, &m->ai.rev,
        &m->cc.rev, &m->act.rev, &m->confirm.rev };
    for (size_t i = 0; i < PN_ARRAY_LEN(r); i++) *r[i] = rev;
}
