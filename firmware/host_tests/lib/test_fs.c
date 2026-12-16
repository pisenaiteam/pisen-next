/* 录音盘：状态、空间、清理、格式化、修复、连电脑、清空 */
#include "lib_t.h"

#define A1 "r261126-1305-00a1"
#define A2 "r261125-0900-00a2"
#define A3 "r261124-0900-00a3"

static const pn_storage_vm_t *sto(fake_t *f) { fake_settle(f); return &fake_m(f)->storage; }
static const pn_list_vm_t *lst(fake_t *f) { fake_settle(f); return &fake_m(f)->list; }
static const pn_row_vm_t *row_of(const pn_row_vm_t *r, int n, const char *id) { for (int i = 0; i < n; i++) if (!strcmp(r[i].id, id)) return &r[i]; return NULL; }
#define ROW(v, id) row_of((v)->rows, (v)->n, id)
static bool mounted(fake_t *f) { return f->mounted[PN_VOL_SD]; }
static void open_sto(fake_t *f) { fake_in(f, PN_IN_GO, PN_PG_STORAGE, 0, NULL); }
static void files(fake_t *f, int kind) { open_sto(f); fake_in(f, PN_IN_FS_KIND, kind, 0, ""); fake_run(f, 50); }
/* 点一行：照 pn_row_vm_t.arg 的约定，arg < 0 就发编号是 -arg 的意图 */
static void tap(fake_t *f, const pn_row_vm_t *r) { REQUIRE(r); REQUIRE(r->arg < 0); char id[PN_S_ID + 16]; PN_COPY(id, r->id); fake_in(f, (pn_intent_type_t)-r->arg, 0, 0, id); }
/* 手机把每一段都收下了 */
static void ack_all(fake_t *f, const char *id, int segs)
{
    for (int i = 1; i <= segs; i++) { char q[200]; PN_FMT(q, "{\"id\":\"%s\",\"seg\":%d,\"crc32\":%u}", id, i, (unsigned)t_seg_crc(f, id, i)); RPC_OK(f, "rec_ack", q); }
}
static int g_work, g_done, g_seen;
static void j_work(void *a) { g_work++; *(int *)a = 1; }
static void j_done(void *a) { g_done++; g_seen = *(int *)a; }

/* ==================== 有没有盘、好不好 ==================== */

PN_TEST(no_disk)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 3000);
    char why[PN_S_HEAD]; int x = 0;
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_NONE); CHECK_INT(pn_fs(f->c)->total, 0);
    CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "录音盘不可用，录不了音");
    CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_E_UNSUPPORTED);
    open_sto(f);
    const pn_storage_vm_t *v = sto(f);
    CHECK_STR(v->left, "录音盘不可用"); CHECK_STR(v->err, "录不了音，别的功能照常用"); CHECK(!v->busy);
    CHECK(!ROW(v, "rec")); CHECK(ROW(v, "memo")); CHECK(ROW(v, "call")); CHECK(ROW(v, "trash")); CHECK(!ROW(v, "usb")); CHECK(!ROW(v, "repair"));
    CHECK_STR(ROW(v, "memo")->sub, "0 条"); CHECK_INT(ROW(v, "memo")->arg, PN_PG_FILES);
    for (int i = 0; i < 4; i++) CHECK_INT(v->seg[i], 0);
    cJSON *r = t_get(f, "fs_stat", "{}"); CHECK_STR(pn_js(t_at(r, "info"), "st", ""), "none"); cJSON_Delete(r);
    r = t_get(f, "fs_list", "{\"kind\":\"memo\",\"limit\":5}"); CHECK_INT(t_len(r, "items"), 0); cJSON_Delete(r);
    RPC_ERR(f, "fs_list", "{\"kind\":\"export\",\"limit\":5}", "no_media");
    RPC_ERR(f, "fs_format", "{}", "no_media"); RPC_ERR(f, "fs_check", "{}", "no_media");
    RPC_ERR(f, "usb_drive", "{\"on\":true}", "not_supported");
    CHECK(!f->sv.confirm_on);
    /* 这些意图在没盘时不出确认，说一句为什么 */
    fake_in(f, PN_IN_FS_REPAIR, 0, 0, ""); CHECK(!f->sv.confirm_on); CHECK_STR(sto(f)->busy_text, "录音盘不可用");
    fake_run(f, 4100); CHECK_STR(sto(f)->busy_text, "");
    CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->fs_ops[FK_FORMAT], 0);
    fake_free(f);
}

/* 真平台（plat_store.c）不会提前说有没有录音盘：第一次挂上的那一刻才报「有」，以后哪次没挂上报「没有」，都排在那件活做完之前 */
static bool g_cap;
static int cap_mount(void *ctx, pn_vol_t v)
{
    int r = fake_fs_port.mount(ctx, v);
    if (v == PN_VOL_SD && g_cap != !r) { g_cap = !r; pn_ev_t e = { .type = PN_EV_CAP }; e.u.cap.cap = PN_CAP_SD; e.u.cap.on = g_cap; CHECK_INT(pn_core_post(((fake_t *)ctx)->c, &e), 0); }
    return r;
}
PN_TEST(cap_comes_with_mount)
{
    static pn_fs_port_t fs; fs = fake_fs_port; fs.mount = cap_mount; g_cap = false;
    fake_t *f = fake_new(NULL); f->port.fs = &fs; fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 100);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_INT(pn_fs(f->c)->total, 468750); CHECK_INT(f->fs_ops[FK_MOUNT], 1); CHECK_STR(pn_js(t_at(fake_push(f, "fs_evt", -1), "info"), "st", ""), "ok");
    t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); CHECK_INT(pn_lib_find(f->c, A1)->segs, 1);
    /* 睡了再醒、重启，都不会被当成没装 */
    fake_run(f, 15000); CHECK(!mounted(f)); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OFF); int x = 0; CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK); fake_settle(f); CHECK_INT(x, 1); CHECK(mounted(f));
    g_cap = false; fake_reboot(f); fake_run(f, 100); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_INT(pn_lib_find(f->c, A1)->segs, 1);
    /* 拔了：报「没有」，但这台明明有过盘，是坏了不是没装。插回来点「修复」前先自己试一次就好 */
    fake_run(f, 15000); fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 3, PN_E_NOTFOUND, false); pn_sd_job(f->c, j_work, j_done, &x); fake_settle(f); CHECK(!g_cap); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); CHECK_STR(pn_fs(f->c)->err, "录音盘没有应答");
    fake_run(f, 31000); CHECK(g_cap); CHECK(pn_fs(f->c)->st == PNE_FS_STATE_OK || pn_fs(f->c)->st == PNE_FS_STATE_OFF);
    fake_free(f);
}

PN_TEST(good_disk_numbers)
{
    fake_t *f = t_boot(); char why[PN_S_HEAD];
    const pn_m_fs_info_t *i = pn_fs(f->c);
    CHECK_INT(i->st, PNE_FS_STATE_OK); CHECK_INT(i->total, 468750); CHECK_INT(i->free, 468750); CHECK_INT(i->free_min, (468750 - 8192) / 180);
    CHECK(pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "");
    t_add(f, &(t_rec_t){ .id = A1, .segs = 3 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 2, .start = T0 - 90000 });
    /* 第二场手机收全了 */
    ack_all(f, A2, 2); fake_run(f, 3000);
    size_t n1 = 0, n; for (int k = 1; k <= 3; k++) { char p[PN_S_URL]; PN_FMT(p, "rec/202611/%s/seg_%04d.opus", A1, k); CHECK(fake_fs_get(f, PN_VOL_SD, p, &n) != NULL); n1 += n; }
    CHECK_INT(i->rec, n1 / 1024 + 3 * 8 + pn_lib_find(f->c, A2)->bytes / 1024 + 2 * 8);
    CHECK_INT(i->cleanable, pn_lib_find(f->c, A2)->bytes / 1024 + 2 * 8);
    CHECK_INT(i->unsynced, 1); CHECK_INT(i->trash, 0);
    open_sto(f);
    const pn_storage_vm_t *v = sto(f);
    CHECK_STR(v->left, "还能录约 42 小时"); CHECK_STR(v->err, ""); CHECK_STR(v->unsynced, "1 场还没传到手机");
    CHECK_HAS(v->seg_text[0], "录音 "); CHECK_HAS(v->seg_text[1], "文字 "); CHECK_HAS(v->seg_text[2], "可清理 "); CHECK_HAS(v->seg_text[3], "空闲 479."); CHECK_INT(v->seg[0], 1); CHECK_INT(v->seg[2], 1); CHECK(v->seg[3] >= 990);
    CHECK_STR(ROW(v, "rec")->sub, "2 场"); CHECK_STR(ROW(v, "trash")->sub, "0 条 · 7 天后清掉"); CHECK_INT(ROW(v, "clean")->arg, -PN_IN_FS_CLEAN); CHECK_STR(ROW(v, "clean")->sub, "声音已经在手机里的");
    cJSON *r = t_get(f, "fs_stat", "{}"); const cJSON *in = t_at(r, "info");
    CHECK_STR(pn_js(in, "st", ""), "ok"); CHECK_INT((int)pn_jn(in, "rec", 0), i->rec); CHECK_INT((int)pn_jn(in, "cleanable", 0), i->cleanable); CHECK_INT((int)pn_jn(in, "unsynced", 0), 1); CHECK_INT((int)pn_jn(in, "free_min", 0), i->free_min);
    cJSON_Delete(r);
    fake_free(f);
}

PN_TEST(idle_powers_down)
{
    fake_t *f = t_boot(); int x = 0; g_work = g_done = 0;
    CHECK(mounted(f)); CHECK_INT(f->sv.n_no_sleep, 1);
    fake_run(f, 20000);
    CHECK(!mounted(f)); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OFF); CHECK_INT(f->sv.n_no_sleep, 0);
    CHECK_INT(pn_fs(f->c)->total, 468750); CHECK(pn_fs_can_rec(f->c, NULL, 0));
    open_sto(f); CHECK_HAS(sto(f)->left, "还能录约");           /* 断着电不是坏了 */
    int evt = fake_push_n(f, "fs_evt");
    /* 有活就自己通电，做完 10 秒再断 */
    CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK); fake_settle(f);
    CHECK_INT(g_work, 1); CHECK_INT(g_done, 1); CHECK_INT(g_seen, 1); CHECK(mounted(f));
    fake_run(f, 9000); CHECK(mounted(f)); fake_run(f, 1500); CHECK(!mounted(f));
    CHECK_INT(fake_push_n(f, "fs_evt"), evt);                    /* 通电断电不吵手机 */
    /* 正在录：有文件开着，不许断 */
    pn_sd_job(f->c, j_work, j_done, &x); f->sv.rec_on = true; fake_run(f, 60000); CHECK(mounted(f));
    f->sv.rec_on = false; f->sv.rec_idle = false; fake_run(f, 30000); CHECK(mounted(f));        /* 停了但文件还没收好 */
    f->sv.rec_idle = true; f->sv.xfer_busy = true; fake_run(f, 30000); CHECK(mounted(f));       /* 正在传 */
    f->sv.xfer_busy = false; fake_run(f, 11000); CHECK(!mounted(f));
    CHECK_INT(f->sv.n_no_sleep, 0);
    fake_free(f);
}

/* 没见过盘、也没应答 = 没装；有应答但认不出 = 有盘，坏了 */
PN_TEST(mount_fail_first_time)
{
    fake_t *f = fake_new(NULL); fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 100, PN_E_IO, false); fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 5000);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_NONE); CHECK_INT(f->fs_ops[FK_MOUNT], 3);
    fake_free(f);
    f = fake_new(NULL); fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 100, PN_E_CRC, false); fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 5000);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); CHECK_STR(pn_fs(f->c)->err, "录音盘上的内容认不出来"); CHECK_INT(f->fs_ops[FK_MOUNT], 1);      /* 认不出来的再试也一样 */
    char why[PN_S_HEAD]; CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "录音盘有问题，去「存储」里修复");
    open_sto(f); const pn_storage_vm_t *v = sto(f);
    CHECK_STR(v->left, "录音盘有问题"); CHECK_STR(v->err, "录音盘上的内容认不出来，现在录不了音"); CHECK_STR(v->rows[0].id, "repair"); CHECK_INT(v->rows[0].arg, -PN_IN_FS_REPAIR); CHECK(!ROW(v, "usb")); CHECK(!ROW(v, "clean"));
    RPC_ERR(f, "fs_list", "{\"kind\":\"log\",\"limit\":5}", "no_media");
    const cJSON *e = fake_push(f, "fs_evt", -1); REQUIRE(e); CHECK_STR(pn_js(t_at(e, "info"), "st", ""), "fault"); CHECK_STR(pn_js(t_at(e, "info"), "err", ""), "录音盘上的内容认不出来");
    CHECK_INT(f->fs_ops[FK_FORMAT], 0);
    fake_free(f);
}

PN_TEST(mount_fail_after_known)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 5000);
    fake_reboot(f); fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 5, PN_E_TIMEOUT, false);
    /* 重启时的第一次试挂已经做过了；断电再来一次，让它挂不上 */
    fake_run(f, 12000); CHECK(!mounted(f));
    int x = 0; g_work = g_done = 0; int m0 = f->fs_ops[FK_MOUNT];
    CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK); fake_settle(f);
    CHECK_INT(g_work, 0); CHECK_INT(g_done, 1); CHECK_INT(g_seen, 0);           /* 挂不上：work 不跑，done 照样叫 */
    CHECK_INT(f->fs_ops[FK_MOUNT] - m0, 3);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); CHECK_STR(pn_fs(f->c)->err, "录音盘读写出错"); CHECK_INT(f->sv.n_no_sleep, 0);
    CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_E_STATE);
    CHECK(pn_lib_find(f->c, A1) != NULL);                        /* 盘坏了，记录还在 */
    /* 30 秒后自己再试：还剩两次失败，第三次就好了 */
    fake_run(f, 31000);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_STR(pn_fs(f->c)->err, ""); CHECK(pn_fs_can_rec(f->c, NULL, 0));
    const cJSON *e = fake_push(f, "fs_evt", -1); REQUIRE(e); CHECK_STR(pn_js(t_at(e, "info"), "st", ""), "ok");
    CHECK_INT(f->fs_ops[FK_FORMAT], 0);
    fake_free(f);
}

PN_TEST(bad_disk_retry_on_page)
{
    fake_t *f = t_boot(); fake_run(f, 11000);
    fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 12, PN_E_IO, false);
    int x = 0; pn_sd_job(f->c, j_work, j_done, &x); fake_settle(f); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT);
    int m0 = f->fs_ops[FK_MOUNT]; fake_run(f, 31000); CHECK_INT(f->fs_ops[FK_MOUNT] - m0, 3);
    fake_run(f, 299000); CHECK_INT(f->fs_ops[FK_MOUNT] - m0, 6);
    fake_run(f, 1800000); CHECK_INT(f->fs_ops[FK_MOUNT] - m0, 9);
    fake_run(f, 7200000); CHECK_INT(f->fs_ops[FK_MOUNT] - m0, 9);              /* 试够了就不再反复通电 */
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT);
    open_sto(f); fake_settle(f); CHECK_INT(f->fs_ops[FK_MOUNT] - m0, 10);      /* 用户来看，再试一次就好了 */
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_HAS(sto(f)->left, "还能录约");
    fake_free(f);
}

/* ==================== 读写错误 ==================== */

static void faults(fake_t *f, int n) { for (int i = 0; i < n; i++) pn_sd_fault(f->c, PN_E_IO); fake_settle(f); }
static int fsst(fake_t *f) { return pn_fs(f->c)->st; }

PN_TEST(fault_then_remount)
{
    fake_t *f = t_boot(); int u0 = f->fs_ops[FK_UNMOUNT], m0 = f->fs_ops[FK_MOUNT];
    pn_sd_fault(f->c, PN_E_IO); pn_sd_fault(f->c, PN_E_IO); fake_settle(f);
    CHECK_INT(f->fs_ops[FK_UNMOUNT], u0);                        /* 两次还不算 */
    pn_sd_fault(f->c, PN_E_NOTFOUND); pn_sd_fault(f->c, PN_E_EXIST); fake_settle(f); CHECK_INT(f->fs_ops[FK_UNMOUNT], u0);      /* 没这个文件不是盘的错 */
    pn_sd_fault(f->c, PN_E_TIMEOUT); fake_settle(f);
    CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 1); CHECK_INT(f->fs_ops[FK_MOUNT], m0 + 1); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(mounted(f));
    CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 1);
    /* 隔得远的不算连着 */
    for (int i = 0; i < 5; i++) { pn_sd_fault(f->c, PN_E_IO); fake_run(f, 61000); }
    CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 1);
    /* 十分钟里重挂了三次还在错：标坏 */
    fake_run(f, 600000);
    for (int k = 0; k < 3; k++) { CHECK_INT(pn_fs(f->c)->st == PNE_FS_STATE_FAULT, 0); for (int i = 0; i < 3; i++) pn_sd_fault(f->c, PN_E_IO); fake_settle(f); fake_run(f, 1000); }
    CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 4);
    for (int i = 0; i < 3; i++) pn_sd_fault(f->c, PN_E_IO); fake_settle(f);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); CHECK_STR(pn_fs(f->c)->err, "录音盘读写出错");
    fake_free(f);
}

PN_TEST(fault_while_recording)
{
    /* 录着也能拆了重挂：rec 每写一次开关一次文件，没写进去的先攒在内存里 */
    fake_t *f = t_boot(); int u0 = f->fs_ops[FK_UNMOUNT], x = 0; f->sv.rec_on = true; f->sv.rec_idle = false; g_work = g_done = 0;
    for (int i = 0; i < 3; i++) pn_sd_fault(f->c, PN_E_IO); CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK); fake_settle(f);
    CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 1); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_INT(g_work, 1); CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 1);      /* 重挂时派来的活排在后面，照做 */
    fake_run(f, 30000); CHECK(mounted(f));                                                         /* 录着就不断电 */
    /* 重挂也救不回来：说坏了，30 秒后自己再试 */
    fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 3, PN_E_TIMEOUT, false); for (int i = 0; i < 3; i++) pn_sd_fault(f->c, PN_E_IO); fake_settle(f); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); CHECK(pn_sd_job(f->c, j_work, j_done, &x) < 0);
    fake_run(f, 31000); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK);
    f->sv.rec_on = false; f->sv.rec_idle = true;
    fake_free(f);
}

/* 正在传文件也照样重挂（每读一块自己开、自己关），传着的时候不断电。重挂那件活派不出去：过一秒再派 */
PN_TEST(fault_while_sending)
{
    fake_t *f = t_boot(); int u0 = f->fs_ops[FK_UNMOUNT]; f->sv.xfer_busy = true;
    faults(f, 3); CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 1); CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 1); CHECK_INT(fsst(f), PNE_FS_STATE_OK); fake_run(f, 30000); CHECK(mounted(f)); CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 1);
    f->lane[PN_LANE_SD].again = 2; faults(f, 3); CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 1); fake_run(f, 2100); CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 2); CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 2); CHECK_INT(fsst(f), PNE_FS_STATE_OK);
    f->sv.xfer_busy = false; fake_run(f, 21000); CHECK(!mounted(f));
    fake_free(f);
}

/* 坏了就断电，再试是重新上电：卡锁死了不断电好不了。反复救、反复坏时越试越稀，不让坏卡一直通着电 */
PN_TEST(bad_card_is_power_cycled)
{
    fake_t *f = t_boot(); int u0 = f->fs_ops[FK_UNMOUNT], m0;
    /* 重挂排上了还没轮到，前面派出去的活又报了几次错：只重挂一遍 */
    f->lane[PN_LANE_SD].hold = true; for (int i = 0; i < 8; i++) pn_sd_fault(f->c, PN_E_IO); fake_run(f, 100); f->lane[PN_LANE_SD].hold = false; fake_settle(f);
    CHECK_INT(f->fs_ops[FK_UNMOUNT], u0 + 1); CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 1); CHECK_INT(fsst(f), PNE_FS_STATE_OK);
    /* 又重挂了两遍还在错：说坏了，断电，不占着不让睡 */
    faults(f, 3); faults(f, 3); CHECK(mounted(f)); faults(f, 3); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); CHECK(!mounted(f)); CHECK_INT(f->sv.n_no_sleep, 0);
    m0 = f->fs_ops[FK_MOUNT]; fake_run(f, 31000); CHECK_INT(fsst(f), PNE_FS_STATE_OK); CHECK_INT(f->fs_ops[FK_MOUNT], m0 + 1);
    /* 刚救回来又坏：这回等 5 分钟，再来等半小时，再来就不自己试了 */
    faults(f, 3); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); fake_run(f, 290000); CHECK_INT(f->fs_ops[FK_MOUNT], m0 + 1); fake_run(f, 11000); CHECK_INT(fsst(f), PNE_FS_STATE_OK); CHECK_INT(f->fs_ops[FK_MOUNT], m0 + 2);
    faults(f, 9); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); fake_run(f, 1790000); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); fake_run(f, 11000); CHECK_INT(fsst(f), PNE_FS_STATE_OK);
    for (int i = 0; i < 4; i++) faults(f, 3); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); CHECK(!mounted(f)); m0 = f->fs_ops[FK_MOUNT]; fake_run(f, 7200000); CHECK_INT(f->fs_ops[FK_MOUNT], m0); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT);
    /* 用户来看：马上试。好好用了一阵再坏，从 30 秒重新数起 */
    open_sto(f); fake_settle(f); CHECK_INT(fsst(f), PNE_FS_STATE_OK);
    for (int k = 0; k < 4; k++) { fake_run(f, 700000); for (int i = 0; i < 4; i++) faults(f, 3); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); fake_run(f, 31000); CHECK_INT(fsst(f), PNE_FS_STATE_OK); }
    /* 等着下一次重试的时候用户又来看：不用等 */
    for (int i = 0; i < 4; i++) faults(f, 3); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); fake_in(f, PN_IN_GO, PN_PG_HOME, 0, NULL); open_sto(f); fake_settle(f); CHECK_INT(fsst(f), PNE_FS_STATE_OK);
    fake_free(f);
}

/* 有人违了约、文件还开着，拆不下来：一直拆不掉就说坏了，等文件关了再断电、再重来 */
static int g_held;
static int held_unmount(void *ctx, pn_vol_t v) { if (v == PN_VOL_SD && g_held) { g_held++; return PN_E_STATE; } return fake_fs_port.unmount(ctx, v); }
PN_TEST(bad_card_with_open_file)
{
    static pn_fs_port_t fs; fs = fake_fs_port; fs.unmount = held_unmount; g_held = 0;
    for (int how = 0; how < 2; how++) {
        fake_t *f = t_boot_fs(&fs); g_held = 1; for (int i = 0; i < 4; i++) { CHECK_INT(fsst(f), PNE_FS_STATE_OK); faults(f, 3); } CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); CHECK(mounted(f)); CHECK_INT(g_held, 5);       /* 重挂三回、断电一回，都没拆动 */
        if (how) { g_held = 0; fake_run(f, 31000); }                                              /* 自己再试之前就关了 */
        else { fake_run(f, 45000); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); CHECK(g_held > 6); g_held = 0; fake_run(f, 5100); }
        CHECK_INT(fsst(f), PNE_FS_STATE_OK); fake_run(f, 11000); CHECK(!mounted(f)); CHECK_INT(f->sv.n_no_sleep, 0);
        fake_free(f);
    }
    /* 自己试的次数用完了，这时文件才关：也要把电断掉，之后不再通电 */
    static const int W[] = { 31000, 301000, 1801000 }; fake_t *f = t_boot_fs(&fs);
    for (int k = 0; k < 4; k++) { g_held = 1; for (int i = 0; i < 4; i++) faults(f, 3); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT); CHECK(mounted(f)); if (k < 3) { g_held = 0; fake_run(f, W[k]); CHECK_INT(fsst(f), PNE_FS_STATE_OK); } }
    fake_run(f, 125000); CHECK(mounted(f)); g_held = 0; fake_run(f, 61000); CHECK(!mounted(f)); int m0 = f->fs_ops[FK_MOUNT]; fake_run(f, 7200000); CHECK_INT(f->fs_ops[FK_MOUNT], m0); CHECK_INT(fsst(f), PNE_FS_STATE_FAULT);
    fake_free(f);
}

/* ==================== 线程忙、线程卡住 ==================== */

PN_TEST(lane_busy_and_stuck)
{
    /* 一开机工作线程就满着：过会儿自己再来 */
    fake_t *f = fake_new(NULL); f->lane[PN_LANE_SD].again = 3; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true);
    fake_run(f, 8000); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(f->lane[PN_LANE_SD].again == 0);
    int x = 0; g_work = g_done = 0;
    f->lane[PN_LANE_SD].again = 1; CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_E_AGAIN); fake_settle(f);
    CHECK_INT(g_done, 0); CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK); fake_settle(f); CHECK_INT(g_done, 1);
    /* 卡住时不断电、不出错；松开后接着走 */
    f->lane[PN_LANE_SD].hold = true; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 60000); CHECK_INT(g_done, 1); CHECK(mounted(f)); CHECK_INT(f->sv.n_no_sleep, 1);
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 100); CHECK_INT(g_done, 2); fake_run(f, 11000); CHECK(!mounted(f)); CHECK_INT(f->sv.n_no_sleep, 0);
    /* 断电那件活派不出去：过一轮再断 */
    pn_sd_job(f->c, j_work, j_done, &x); fake_settle(f); f->lane[PN_LANE_SD].again = 1; fake_run(f, 10500); CHECK(mounted(f)); fake_run(f, 10500); CHECK(!mounted(f));
    fake_free(f);
}

/* ==================== 独占整个盘的事 ==================== */

/* 最后一条 op_done 对不对。err NULL = 办成了 */
#define OP_DONE(f, op_, err_, text_) do { const cJSON *p_ = fake_push((f), "op_done", -1); REQUIRE(p_); CHECK_STR(pn_js(p_, "op", ""), op_); \
    CHECK_STR(pn_js(p_, "err", ""), err_); CHECK_INT(pn_jb(p_, "ok", false), !*(err_)); CHECK_STR(pn_js(p_, "text", ""), text_); } while (0)

PN_TEST(format_asks_then_clears)
{
    fake_t *f = t_boot(); char why[PN_S_HEAD]; const char *e;
    t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 90000 }); ack_all(f, A2, 1);
    fake_fs_put(f, PN_VOL_SD, "log/d1.txt", "x", 1);
    cJSON *r = fake_rpc(f, "fs_format", "{}", &e); CHECK_STR(e, "ok"); CHECK((int)pn_jn(r, "op_id", 0) > 0); cJSON_Delete(r);
    CHECK(f->sv.confirm_on); CHECK_STR(f->sv.confirm_title, "清空录音盘？"); CHECK_STR(f->sv.confirm_yes, "清空");
    CHECK_STR(f->sv.confirm_body, "里面 2 场录音的声音会全部删掉，其中 1 场还没传到手机，删了找不回来。三句话和待办还在。");
    CHECK_INT(f->fs_ops[FK_FORMAT], 0); fake_run(f, 5000); CHECK_INT(f->fs_ops[FK_FORMAT], 0);      /* 没按就不动 */
    fake_answer(f, false); OP_DONE(f, "fs_format", "cancelled", "在背夹上取消了"); CHECK_INT(f->fs_ops[FK_FORMAT], 0); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0001.opus"));
    /* 按了确认 */
    RPC_OK(f, "fs_format", "{}"); int stop = f->sv.n_xfer_stop; fake_answer(f, true); fake_run(f, 500);
    CHECK(f->sv.n_xfer_stop > stop); CHECK_INT(f->fs_ops[FK_FORMAT], 1); OP_DONE(f, "fs_format", "", "录音盘清空好了");
    CHECK_INT(t_fs_n(f, "rec"), 0); CHECK(!fake_fs_has(f, PN_VOL_SD, "log/d1.txt"));
    size_t n; const uint8_t *v = fake_fs_get(f, PN_VOL_SD, "sys/vol.json", &n); REQUIRE(v); cJSON *j = cJSON_ParseWithLength((const char *)v, n); CHECK_STR(pn_js(j, "schema", ""), "pisen.vol/1"); CHECK_INT(strlen(pn_js(j, "id", "")), 16); CHECK((int64_t)pn_jn(j, "at", 0) >= T0); cJSON_Delete(j);
    /* 记录还在，声音没了：手机有的写手机有，没有的就是没了 */
    const pn_m_rec_t *a = pn_lib_find(f->c, A1), *b = pn_lib_find(f->c, A2); REQUIRE(a && b);
    CHECK_INT(a->audio, PNE_AUDIO_WHERE_NONE); CHECK_INT(b->audio, PNE_AUDIO_WHERE_PHONE);
    CHECK_INT(pn_fs(f->c)->rec, 0); CHECK_INT(pn_fs(f->c)->unsynced, 0); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(pn_fs_can_rec(f->c, why, sizeof why));
    fake_free(f);
}

PN_TEST(format_refused_when_busy)
{
    fake_t *f = t_boot();
    f->sv.rec_on = true; RPC_ERR(f, "fs_format", "{}", "recording"); RPC_ERR(f, "fs_check", "{}", "recording"); f->sv.rec_on = false;
    f->sv.rec_idle = false; RPC_ERR(f, "fs_format", "{}", "recording"); f->sv.rec_idle = true;
    f->sv.call_on = true; RPC_ERR(f, "fs_format", "{}", "in_call"); f->sv.call_on = false;
    f->sv.ota_on = true; RPC_ERR(f, "fs_format", "{}", "busy"); f->sv.ota_on = false;
    f->sv.xfer_busy = true; RPC_ERR(f, "fs_format", "{}", "busy"); RPC_ERR(f, "fs_check", "{}", "busy"); f->sv.xfer_busy = false;
    CHECK(!f->sv.confirm_on);
    /* 问的时候能做，按下去的时候开始录了：不做，说清楚 */
    RPC_OK(f, "fs_format", "{}"); open_sto(f); f->sv.rec_on = true; fake_answer(f, true); fake_run(f, 200);
    CHECK_INT(f->fs_ops[FK_FORMAT], 0); OP_DONE(f, "fs_format", "busy", ""); CHECK_STR(sto(f)->busy_text, "正在录音，停了再来"); f->sv.rec_on = false;
    /* 做的时候别的活排不进来，录音也说等一等 */
    RPC_OK(f, "fs_format", "{}"); f->lane[PN_LANE_SD].hold = true; fake_answer(f, true); fake_run(f, 100);
    char why[PN_S_HEAD]; int x = 0; CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_E_AGAIN); CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "录音盘正忙，等一会儿");
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_BUSY); CHECK(sto(f)->busy); CHECK_STR(sto(f)->busy_text, "正在清空…");
    RPC_ERR(f, "fs_format", "{}", "busy"); RPC_ERR(f, "fs_list", "{\"kind\":\"log\",\"limit\":5}", "busy");
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 500); OP_DONE(f, "fs_format", "", "录音盘清空好了"); CHECK(!sto(f)->busy); CHECK_STR(sto(f)->busy_text, "录音盘清空好了");
    fake_free(f);
}

PN_TEST(format_fails)
{
    fake_t *f = t_boot(); fake_fs_fail(f, PN_VOL_SD, FK_FORMAT, 0, 1, PN_E_IO, false);
    RPC_OK(f, "fs_format", "{}"); fake_answer(f, true); fake_run(f, 500);
    OP_DONE(f, "fs_format", "io", "没格式化成，录音盘可能坏了"); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); CHECK_INT(f->sv.n_no_sleep, 0);
    /* 坏盘上还能再按一次格式化，这次成了 */
    RPC_OK(f, "fs_format", "{}"); fake_answer(f, true); fake_run(f, 500); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(fake_fs_has(f, PN_VOL_SD, "sys/vol.json"));
    fake_free(f);
}

/* 内容认不出来：先修（修不了盘），再问要不要清空 */
PN_TEST(repair_then_offer_format)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 12000);
    fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 2, PN_E_CRC, false); int x = 0; pn_sd_job(f->c, j_work, j_done, &x); fake_settle(f); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT);
    open_sto(f); fake_run(f, 100); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT);               /* 认不出内容的，进页面不自己重试 */
    CHECK(fake_gesture(f, PN_G_LEFT, 100));                      /* 左键 = 修复 */
    CHECK(f->sv.confirm_on); CHECK_STR(f->sv.confirm_title, "检查并修复？"); fake_answer(f, true); fake_run(f, 500);
    CHECK_INT(f->fs_ops[FK_FORMAT], 0);
    CHECK(f->sv.confirm_on); CHECK_STR(f->sv.confirm_title, "修不好，要清空才能用"); fake_answer(f, false); fake_run(f, 100);
    CHECK_INT(f->fs_ops[FK_FORMAT], 0); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT);
    tap(f, ROW(sto(f), "repair")); fake_answer(f, true); fake_run(f, 500);                       /* 这次挂上了 */
    CHECK(!f->sv.confirm_on); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_STR(sto(f)->busy_text, "没发现问题"); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP);
    fake_free(f);
}

PN_TEST(check_finds_and_fixes)
{
    fake_t *f = t_boot(); for (int i = 0; i < 6; i++) { char id[PN_S_ID]; PN_FMT(id, "r261126-%02d05-00b%d", 10 + i, i); t_add(f, &(t_rec_t){ .id = id, .segs = 2, .start = T0 - 20000 + i * 600 }); }
    RPC_OK(f, "fs_check", "{}"); CHECK(!f->sv.confirm_on); fake_run(f, 1000); OP_DONE(f, "fs_check", "", "没发现问题");
    /* 弄坏一场的元数据和段表，另一场少一个段文件 */
    const char *D = "rec/202611/r261126-1005-00b0"; char p[PN_S_URL]; fake_fs_put(f, PN_VOL_SD, "rec/202611/r261126-1005-00b0/meta.a.json", "xx", 2);
    PN_FMT(p, "%s/index.jsonl", D); fake_fs_put(f, PN_VOL_SD, p, "{bad\n", 5);
    RPC_OK(f, "fs_check", "{\"repair\":false}"); fake_run(f, 1000); OP_DONE(f, "fs_check", "", "有 1 场录音要修复");
    size_t n; const uint8_t *b = fake_fs_get(f, PN_VOL_SD, p, &n); CHECK_INT(n, 5); CHECK_MEM(b, "{bad\n", 5);                        /* 只看不改 */
    RPC_OK(f, "fs_check", "{\"repair\":true}"); CHECK(f->sv.confirm_on); CHECK_STR(f->sv.confirm_body, "会把认不出来的录音补回来，不会删录音。检查的时候不能录音。");
    fake_answer(f, true); fake_run(f, 2000); OP_DONE(f, "fs_check", "", "修好了 1 场录音");
    /* 段表补回来了：每行都能解开，CRC 和文件对得上 */
    b = fake_fs_get(f, PN_VOL_SD, p, &n); REQUIRE(b); char *t = malloc(n + 1); memcpy(t, b, n); t[n] = 0; CHECK_HAS(t, "\"crc32\""); free(t);
    char *m = t_safe_get(f, PN_VOL_SD, "rec/202611/r261126-1005-00b0/meta.a.json"), *m2 = t_safe_get(f, PN_VOL_SD, "rec/202611/r261126-1005-00b0/meta.b.json"); CHECK((m && strstr(m, "r261126-1005-00b0")) || (m2 && strstr(m2, "r261126-1005-00b0"))); free(m); free(m2);
    RPC_OK(f, "fs_check", "{}"); fake_run(f, 1000); OP_DONE(f, "fs_check", "", "没发现问题");
    cJSON *g = t_get(f, "rec_get", "{\"id\":\"r261126-1005-00b0\"}"); CHECK_INT(t_len(g, "segs"), 2); CHECK_INT((int)pn_jn(t_i(g, "segs", 0), "crc32", 0), (int)t_seg_crc(f, "r261126-1005-00b0", 1)); cJSON_Delete(g);
    /* 检查的时候不能录，页上有进度 */
    f->lane[PN_LANE_SD].hold = true; RPC_OK(f, "fs_check", "{}"); char why[PN_S_HEAD]; fake_run(f, 10); CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "正在检查录音盘，等一会儿");
    open_sto(f); CHECK(sto(f)->busy); CHECK_STR(sto(f)->busy_text, "正在检查…"); f->lane[PN_LANE_SD].hold = false; fake_run(f, 1000); CHECK(pn_fs_can_rec(f->c, why, sizeof why)); CHECK(!sto(f)->busy); CHECK_STR(sto(f)->busy_text, "没发现问题");
    /* 读到一半盘出错：说没检查完，不当成没问题 */
    fake_fs_fail(f, PN_VOL_SD, FK_LIST, 0, 4, PN_E_IO, false); RPC_OK(f, "fs_check", "{}"); fake_run(f, 2000); OP_DONE(f, "fs_check", "io", "没检查完，录音盘读写出错");
    fake_free(f);
}

/* 单份文件断电留下的 .tmp：正式的好就收掉；正式的坏了它就是唯一一份好的，修复时不能当垃圾删。
 * rec 留在段文件旁边的 .part .tmp 可能和 .opus 是同一份内容，一律不碰 */
PN_TEST(check_leaves_the_only_good_copy)
{
    static const char TX[] = "{\"id\":\"" A1 "\",\"rev\":1,\"page\":0,\"pages\":1,\"items\":[{\"i\":0,\"t0_ms\":0,\"spk\":1,\"text\":\"%s\"}]}"; char *t;
    for (int bad = 0; bad < 2; bad++) {
        fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); fake_run(f, 2000); char q[300];
        RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"一\"],\"todos\":[],\"pages\":1}"); PN_FMT(q, TX, "原来的字"); RPC_OK(f, "text_put", q); fake_run(f, 2000);
        t = t_safe_get(f, PN_VOL_SD, "rec/202611/" A1 "/text_000.json"); REQUIRE(t); t_safe_put(f, "rec/202611/" A1 "/text_000.json.tmp", t, 1); free(t);
        if (bad) fake_fs_put(f, PN_VOL_SD, "rec/202611/" A1 "/text_000.json", "PN1 1 0000", 10);                 /* 断在重写正式那份的时候 */
        fake_fs_put(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0002.tmp", "x", 1); fake_fs_put(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0002.part", "x", 1);
        RPC_OK(f, "fs_check", "{\"repair\":true}"); fake_answer(f, true); fake_run(f, 3000); CHECK_INT(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/text_000.json.tmp"), bad);
        CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0002.tmp")); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0002.part"));
        f->sv.linked = false; fake_in(f, PN_IN_GO, PN_PG_TEXT, 0, A1); fake_run(f, 500); CHECK_INT(fake_m(f)->text.n, 1); CHECK_STR(fake_m(f)->text.rows[0].text, "原来的字"); f->sv.linked = true;
        PN_FMT(q, TX, "新的字"); RPC_OK(f, "text_put", q); fake_run(f, 500); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/text_000.json.tmp")); t = t_safe_get(f, PN_VOL_SD, "rec/202611/" A1 "/text_000.json"); REQUIRE(t); CHECK_HAS(t, "新的字"); free(t);
        fake_free(f);
    }
}

/* 盘上有、索引里没有的：先说有问题，修了以后进列表；空目录收掉；救不回来的照实说 */
PN_TEST(check_adopts_orphans)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 2000);
    t_rec(f, &(t_rec_t){ .id = A2, .segs = 2, .start = T0 - 90000, .title = "孤儿" }, NULL);                       /* 文件都好，只是索引里没有 */
    t_rec(f, &(t_rec_t){ .id = "r261120-1030-00d1", .segs = 3, .no_meta = true, .no_index = true }, NULL);      /* 只剩声音 */
    fake_fs_put(f, PN_VOL_SD, "rec/202611/r261121-1030-00d2/x", "", 0); f->cur_lane = PN_LANE_SD; CHECK(!f->port.fs->unlink_(f, PN_VOL_SD, "rec/202611/r261121-1030-00d2/x")); f->cur_lane = -1;
    fake_fs_put(f, PN_VOL_SD, "rec/202611/r261122-1030-00d3/marks.jsonl", "??", 2);                                  /* 一段声音都没有 */
    fake_fs_put(f, PN_VOL_SD, "rec/202610/r261123-1030-00d4/seg_0001.opus", "??", 2);                                /* 放错月份的不是我们建的，不碰 */
    RPC_OK(f, "fs_check", "{}"); fake_run(f, 3000); OP_DONE(f, "fs_check", "", "有 4 场录音要修复"); CHECK(!pn_lib_find(f->c, A2)); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/r261121-1030-00d2"));
    RPC_OK(f, "fs_check", "{\"repair\":true}"); fake_answer(f, true); fake_run(f, 5000); OP_DONE(f, "fs_check", "", "修好了 3 场，还有 1 场修不了");
    const pn_m_rec_t *r = pn_lib_find(f->c, A2); REQUIRE(r); CHECK_STR(r->title, "孤儿"); CHECK_INT(r->segs, 2); CHECK_INT(r->audio, PNE_AUDIO_WHERE_CLIP);
    r = pn_lib_find(f->c, "r261120-1030-00d1"); REQUIRE(r); CHECK_INT(r->segs, 3); CHECK_INT(r->dur_ms, 18000); CHECK(r->recovered); CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK(r->clock); pn_tm_t t; pn_tm(r->start * 1000, 480, &t); CHECK_INT(t.day, 20); CHECK_INT(t.hour, 10); CHECK_INT(t.min, 30);
    CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/r261121-1030-00d2")); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/r261122-1030-00d3/marks.jsonl")); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202610/r261123-1030-00d4/seg_0001.opus"));
    CHECK(!pn_lib_find(f->c, "r261123-1030-00d4")); CHECK(!pn_lib_find(f->c, "r261122-1030-00d3"));
    fake_free(f);
}

/* ==================== 连电脑 ==================== */

PN_TEST(usb_drive_round_trip)
{
    fake_t *f = t_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); char why[PN_S_HEAD]; int x = 0;
    open_sto(f); CHECK_STR(ROW(sto(f), "usb")->title, "连电脑"); CHECK_INT(ROW(sto(f), "usb")->arg, -PN_IN_FS_USB);
    /* 没插线 */
    tap(f, ROW(sto(f), "usb")); CHECK(!f->sv.confirm_on); CHECK_STR(sto(f)->busy_text, "先用数据线把背夹接到电脑上");
    RPC_OK(f, "usb_drive", "{\"on\":true}"); OP_DONE(f, "usb_drive", "busy", "先用数据线把背夹接到电脑上"); CHECK(!f->sv.confirm_on);
    f->usb_attached = true;
    /* 手机发起，屏上说不 */
    RPC_OK(f, "usb_drive", "{\"on\":true}"); CHECK_STR(f->sv.confirm_title, "让电脑读录音盘？"); CHECK(!f->usb_drive); fake_answer(f, false); OP_DONE(f, "usb_drive", "cancelled", "在背夹上取消了"); CHECK(!f->usb_drive);
    /* 说好 */
    RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 500);
    CHECK(f->usb_drive); CHECK(!mounted(f)); OP_DONE(f, "usb_drive", "", "已经交给电脑"); CHECK(f->sv.notice_on); CHECK_STR(f->sv.notice_title, "电脑正在使用"); CHECK_HAS(f->sv.notice_body, "不能录音");
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_USB); CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "电脑正在用录音盘，先结束再录"); CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_E_STATE);
    const cJSON *e = fake_push(f, "fs_evt", -1); CHECK_STR(pn_js(t_at(e, "info"), "st", ""), "usb");
    RPC_ERR(f, "fs_format", "{}", "busy"); RPC_ERR(f, "fs_list", "{\"kind\":\"log\",\"limit\":3}", "busy");
    RPC_OK(f, "usb_drive", "{\"on\":true}"); OP_DONE(f, "usb_drive", "", "已经交给电脑"); CHECK(!f->sv.confirm_on);              /* 已经开着，再要一次 */
    fake_run(f, 300000); CHECK(!mounted(f)); CHECK(f->usb_drive); CHECK_INT(f->sv.n_no_sleep, 1);          /* 这段时间谁也不碰盘 */
    /* 屏上按「结束」 */
    REQUIRE(f->sv.notice.fn); f->sv.notice.fn(f->c, f->sv.notice.arg); fake_run(f, 100);
    CHECK(!f->usb_drive); CHECK(!f->sv.notice_on); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OFF); CHECK(pn_fs_can_rec(f->c, NULL, 0)); CHECK_INT(f->sv.n_no_sleep, 0);
    CHECK_INT(pn_sd_job(f->c, j_work, j_done, &x), PN_OK); fake_settle(f); CHECK(mounted(f));
    /* 电脑弹出、线拔了、手机说结束：都会收回来 */
    for (int k = 0; k < 3; k++) {
        open_sto(f); tap(f, ROW(sto(f), "usb")); fake_answer(f, true); fake_run(f, 300); CHECK(f->usb_drive); CHECK(f->sv.notice_on);
        if (k == 0) fake_ev(f, (pn_ev_t){ .type = PN_EV_USB_DRIVE_END }); else if (k == 1) fake_ev(f, (pn_ev_t){ .type = PN_EV_USB, .u.n = 0 }); else RPC_OK(f, "usb_drive", "{\"on\":false}");
        fake_run(f, 100); CHECK(!f->usb_drive); CHECK(!f->sv.notice_on); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OFF);
    }
    RPC_OK(f, "usb_drive", "{\"on\":false}"); OP_DONE(f, "usb_drive", "", "");                     /* 本来就没开：也算成 */
    CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP);
    fake_free(f);
}

PN_TEST(usb_refused_when_busy)
{
    fake_t *f = t_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; open_sto(f);
    f->sv.rec_on = true; RPC_ERR(f, "usb_drive", "{\"on\":true}", "recording"); tap(f, ROW(sto(f), "usb")); CHECK(!f->sv.confirm_on); CHECK_STR(sto(f)->busy_text, "正在录音，停了再来"); f->sv.rec_on = false;
    f->sv.call_on = true; RPC_ERR(f, "usb_drive", "{\"on\":true}", "in_call"); f->sv.call_on = false;
    /* 正在传文件：手机来要、在背夹上点，都不打断它 */
    f->sv.xfer_busy = true; RPC_ERR(f, "usb_drive", "{\"on\":true}", "busy"); tap(f, ROW(sto(f), "usb")); CHECK(!f->sv.confirm_on); CHECK_STR(sto(f)->busy_text, "正在传文件，传完再来"); fake_run(f, 4100); CHECK_STR(sto(f)->busy_text, "");
    fake_in(f, PN_IN_FS_REPAIR, 0, 0, ""); CHECK(!f->sv.confirm_on); CHECK_STR(sto(f)->busy_text, "正在传文件，传完再来"); RPC_OK(f, "usb_drive", "{\"on\":false}"); CHECK_INT(f->sv.n_xfer_stop, 0); f->sv.xfer_busy = false;
    /* 问完了才开始传的：用户已经点了头，叫它停。有人就是放不开手：等 5 秒，还不行就算了，盘还是自己的 */
    tap(f, ROW(sto(f), "usb")); f->sv.xfer_busy = true; int n = f->sv.n_xfer_stop; fake_answer(f, true); CHECK(f->sv.n_xfer_stop > n); fake_run(f, 4000); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_BUSY); CHECK_STR(sto(f)->busy_text, "正在交给电脑…");
    fake_run(f, 2000); CHECK(!f->usb_drive); CHECK(mounted(f)); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_STR(sto(f)->busy_text, "录音盘正忙，过一会儿再来"); f->sv.xfer_busy = false;
    /* 有文件没关，平台不让卸 */
    fake_fs_fail(f, PN_VOL_SD, FK_UNMOUNT, 0, 1, PN_E_STATE, false); RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 500);
    CHECK(!f->usb_drive); OP_DONE(f, "usb_drive", "busy", "没连上电脑，过一会儿再来"); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK);
    fake_run(f, 11000); CHECK(!mounted(f)); CHECK_INT(f->sv.n_no_sleep, 0);
    fake_free(f);
}

/* ==================== 清理 ==================== */

PN_TEST(clean_keeps_text)
{
    fake_t *f = t_boot();
    t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 2, .start = T0 - 90000 }); t_add(f, &(t_rec_t){ .id = A3, .segs = 1, .start = T0 - 180000 });
    open_sto(f);
    /* 手机还没有：什么都不删 */
    cJSON *r = t_get(f, "fs_clean", "{\"dry\":false}"); CHECK_INT((int)pn_jn(r, "n", -1), 0); cJSON_Delete(r); CHECK(!ROW(sto(f), "clean"));
    fake_in(f, PN_IN_FS_CLEAN, 0, 0, ""); CHECK(!f->sv.confirm_on); CHECK_STR(sto(f)->busy_text, "没有可以清理的，先把录音传到手机");
    ack_all(f, A2, 2); ack_all(f, A3, 1); fake_run(f, 3000);
    const pn_row_vm_t *w = ROW(sto(f), "clean"); REQUIRE(w); uint32_t kb = pn_fs(f->c)->cleanable; char z[PN_S_SHORT]; pn_fmt_size(z, sizeof z, (uint64_t)kb * 1024); CHECK_STR(w->value, z);
    /* 只算不删 */
    r = t_get(f, "fs_clean", "{\"dry\":true}"); CHECK_INT((int)pn_jn(r, "n", 0), 2); CHECK_INT((int)pn_jn(r, "freed_kb", 0), kb); cJSON_Delete(r); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0001.opus"));
    /* 点清理 → 确认 → 删 */
    tap(f, ROW(sto(f), "clean")); CHECK_STR(f->sv.confirm_title, "删掉 2 场录音的声音？"); CHECK_HAS(f->sv.confirm_body, "这些声音手机里都有了"); CHECK_HAS(f->sv.confirm_body, "文字和三句话都留着"); fake_answer(f, false);
    CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0001.opus")); CHECK(fake_gesture(f, PN_G_LEFT, 100)); fake_answer(f, true); fake_run(f, 2000);
    CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0001.opus")); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0002.opus")); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A3 "/seg_0001.opus"));
    CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/index.jsonl")); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0001.opus"));      /* 段表、元数据留着；手机没有的不动 */
    PN_FMT(z, "清出了 "); CHECK_HAS(sto(f)->busy_text, z); CHECK(!ROW(sto(f), "clean")); CHECK_INT(pn_fs(f->c)->cleanable, 0);
    CHECK_INT(pn_lib_find(f->c, A2)->audio, PNE_AUDIO_WHERE_PHONE); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP);
    CHECK_INT(pn_fs(f->c)->unsynced, 1);
    fake_free(f);
}

PN_TEST(clean_from_phone)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); ack_all(f, A1, 2); fake_run(f, 3000);
    RPC_ERR(f, "fs_clean", "{}", "bad_field:dry"); RPC_ERR(f, "fs_clean", "{\"dry\":1}", "bad_field:dry");
    f->sv.rec_on = true; RPC_ERR(f, "fs_clean", "{\"dry\":false}", "recording"); cJSON *r = t_get(f, "fs_clean", "{\"dry\":true}"); CHECK_INT((int)pn_jn(r, "n", 0), 1); cJSON_Delete(r); f->sv.rec_on = false;
    f->sv.xfer_busy = true; RPC_ERR(f, "fs_clean", "{\"dry\":false}", "busy"); f->sv.xfer_busy = false;
    uint32_t kb = pn_fs(f->c)->cleanable; r = t_get(f, "fs_clean", "{\"dry\":false}"); CHECK_INT((int)pn_jn(r, "n", 0), 1); CHECK_INT((int)pn_jn(r, "freed_kb", 0), kb); cJSON_Delete(r);
    CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0001.opus"));
    r = t_get(f, "fs_clean", "{\"dry\":false}"); CHECK_INT((int)pn_jn(r, "n", -1), 0); cJSON_Delete(r);
    /* 盘卡住：8 秒先应答一个「清了多少」，不让手机等到超时；松开后接着清完 */
    t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 90000 }); ack_all(f, A2, 1); fake_run(f, 2000); f->lane[PN_LANE_SD].hold = true; int64_t t0 = f->now;
    r = t_get(f, "fs_clean", "{\"dry\":false}"); CHECK_INT((int)pn_jn(r, "n", -1), 0); cJSON_Delete(r); CHECK(f->now - t0 < 9500); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0001.opus"));
    int ev = fake_push_n(f, "fs_evt"); f->lane[PN_LANE_SD].hold = false; fake_run(f, 3000);
    CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0001.opus")); CHECK(fake_push_n(f, "fs_evt") > ev); CHECK_INT(pn_lib_find(f->c, A2)->audio, PNE_AUDIO_WHERE_PHONE);
    fake_free(f);
}

/* 空间不够了自己清：先最近删除，再从旧到新删手机已经有的声音；手机没有的绝不动 */
PN_TEST(auto_clean_order)
{
    fake_t *f = t_boot(); char id[PN_S_ID]; size_t n; int64_t kb = 0;
    for (int i = 0; i < 6; i++) { PN_FMT(id, "r2611%02d-0900-00c%d", 10 + i, i); t_add(f, &(t_rec_t){ .id = id, .segs = 4, .pk = 1000, .start = T0 - (16 - i) * 86400 }); }
    for (int i = 0; i < 6; i++) { if (i == 1) continue; PN_FMT(id, "r2611%02d-0900-00c%d", 10 + i, i); ack_all(f, id, 4); }          /* 11 号那场手机没有 */
    RPC_OK(f, "rec_remove", "{\"id\":\"r261115-0900-00c5\"}"); fake_run(f, 3000);
    CHECK_INT(t_fs_n(f, "trash"), 1); for (int k = 1; k <= 4; k++) { char p[PN_S_URL]; PN_FMT(p, "rec/202611/r261110-0900-00c0/seg_%04d.opus", k); fake_fs_get(f, PN_VOL_SD, p, &n); kb += (int64_t)n / 1024; }
    CHECK(kb > 100);
    /* 让空闲掉到 100 MB 以下一点点：要清到 120 MB，最近删除不够，再删一两场就够 */
    uint64_t used = f->cap[PN_VOL_SD] - (uint64_t)pn_fs(f->c)->free * 1024; f->cap[PN_VOL_SD] = used + 99ull * 1024 * 1024;
    f->sv.set.auto_clean = false; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); int x = 0; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 6000);
    CHECK_INT(t_fs_n(f, "trash"), 1); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/r261110-0900-00c0/seg_0001.opus"));              /* 关着就不清 */
    /* 正在录：不抢盘，停了再清 */
    f->sv.set.auto_clean = true; f->sv.rec_on = true; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_run(f, 6000); CHECK_INT(t_fs_n(f, "trash"), 1);
    f->sv.rec_on = false; pn_bus(f->c, PN_BUS_REC, 0, ""); fake_run(f, 8000);
    CHECK_INT(t_fs_n(f, "trash"), 0); CHECK(!pn_lib_find(f->c, "r261115-0900-00c5"));
    CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/r261110-0900-00c0/seg_0001.opus"));
    CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/r261111-0900-00c1/seg_0001.opus")); CHECK_INT(pn_lib_find(f->c, "r261111-0900-00c1")->audio, PNE_AUDIO_WHERE_CLIP);
    CHECK_INT(pn_lib_find(f->c, "r261110-0900-00c0")->audio, PNE_AUDIO_WHERE_PHONE);
    CHECK(fake_trace_n(f, PN_T_STORE_CLEAN) >= 1); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

/* 清完还是不够：出一张卡；回到 60 MB 以上才收走 */
PN_TEST(low_space_card)
{
    fake_t *f = t_boot(); int x = 0; t_add(f, &(t_rec_t){ .id = A1, .segs = 1 });
    f->cap[PN_VOL_SD] = f->cap[PN_VOL_SD] - (uint64_t)pn_fs(f->c)->free * 1024 + 45ull * 1024 * 1024;
    pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 4000);
    CHECK_INT(f->sv.n_card, 1); const pn_m_card_t *k = &f->sv.card[0]; CHECK_STR(k->id, "ck-storage"); CHECK_INT(k->kind, PNE_CARD_KIND_STORAGE); CHECK_STR(k->title, "录音快放不下了，连上手机传一下"); CHECK_HAS(k->body, "有 1 场只在背夹里"); CHECK(k->show_at > f->epoch / 1000 - 5 && k->show_at <= f->epoch / 1000); CHECK_INT(k->expire_at - k->show_at, 7 * 86400);
    CHECK(pn_fs_can_rec(f->c, NULL, 0)); CHECK_INT(pn_fs(f->c)->free_min, (45 * 1024 - 8192) / 180);
    f->cap[PN_VOL_SD] += 10ull * 1024 * 1024; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 4000); CHECK_INT(f->sv.n_card, 1);      /* 55 MB：还不收，免得来回跳 */
    f->cap[PN_VOL_SD] += 10ull * 1024 * 1024; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 4000); CHECK_INT(f->sv.n_card, 0);
    /* 只剩 9 分钟：不让录，说剩多少 */
    f->cap[PN_VOL_SD] -= 65ull * 1024 * 1024; f->cap[PN_VOL_SD] += (8192 + 9 * 180 + 60) * 1024ull; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 4000);
    char why[PN_S_HEAD]; CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "只剩 9 分钟，先去「存储」里清理"); open_sto(f); CHECK_STR(sto(f)->left, "还能录约 9 分钟");
    f->cap[PN_VOL_SD] -= 9 * 180 * 1024; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 4000); CHECK_STR(sto(f)->left, "录不下了"); CHECK_INT(pn_fs(f->c)->free_min, 0);
    fake_free(f);
}

/* ==================== 文件列表、删除、回收站 ==================== */

PN_TEST(list_and_remove_recs)
{
    fake_t *f = t_boot(); char id[PN_S_ID], q[200];
    for (int i = 0; i < 21; i++) { PN_FMT(id, "r261120-%02d00-%04d", i, i); t_add(f, &(t_rec_t){ .id = id, .segs = 1, .pk = 3, .start = T0 - 600000 + i * 3600, .title = i == 20 ? "最新的" : "周会" }); }
    RPC_ERR(f, "fs_list", "{\"kind\":\"junk\",\"limit\":5}", "bad_field:kind"); RPC_ERR(f, "fs_list", "{\"kind\":\"rec\"}", "bad_field:limit"); RPC_ERR(f, "fs_list", "{\"kind\":\"rec\",\"limit\":0}", "bad_field:limit"); RPC_ERR(f, "fs_list", "{\"kind\":\"rec\",\"limit\":5,\"cursor\":\"r-none\"}", "not_found");
    /* 一页最多 16 条，翻到底没有 next，不重不漏 */
    cJSON *r = t_get(f, "fs_list", "{\"kind\":\"rec\",\"limit\":100}"); CHECK_INT(t_len(r, "items"), 16); const cJSON *a = t_i(r, "items", 0); CHECK_STR(pn_js(a, "title", ""), "最新的"); CHECK_STR(pn_js(a, "audio", ""), "clip"); CHECK_INT((int)pn_jn(a, "files", 0), 1); CHECK_STR(pn_js(a, "kind", ""), "rec");
    char next[PN_S_NAME]; PN_COPY(next, pn_js(r, "next", "")); CHECK_STR(next, "r261120-0500-0005"); cJSON_Delete(r);
    PN_FMT(q, "{\"kind\":\"rec\",\"limit\":16,\"cursor\":\"%s\"}", next); r = t_get(f, "fs_list", q); CHECK_INT(t_len(r, "items"), 5); CHECK_STR(pn_js(t_i(r, "items", 0), "id", ""), "r261120-0400-0004"); CHECK(!t_at(r, "next")); cJSON_Delete(r);
    /* 删：坏编号整条拒绝；不是这一类的不动、不算数 */
    RPC_ERR(f, "fs_remove", "{\"kind\":\"rec\",\"ids\":[]}", "bad_field:ids"); RPC_ERR(f, "fs_remove", "{\"kind\":\"rec\",\"ids\":[\"../../x\"]}", "bad_field:ids"); RPC_ERR(f, "fs_remove", "{\"kind\":\"zzz\",\"ids\":[\"a\"]}", "bad_field:kind");
    r = t_get(f, "fs_remove", "{\"kind\":\"memo\",\"ids\":[\"r261120-0400-0004\"]}"); CHECK_INT((int)pn_jn(r, "n", -1), 0); cJSON_Delete(r); CHECK(pn_lib_find(f->c, "r261120-0400-0004"));
    r = t_get(f, "fs_remove", "{\"kind\":\"rec\",\"ids\":[\"r261120-0400-0004\",\"r261120-0300-0003\",\"r-nope\"]}"); CHECK_INT((int)pn_jn(r, "n", 0), 2); CHECK_INT((int)pn_jn(r, "freed_kb", -1), 0); cJSON_Delete(r);      /* 进回收站，地方没腾出来 */
    fake_run(f, 2000); CHECK_INT(t_fs_n(f, "trash"), 2); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/r261120-0400-0004")); CHECK_INT(pn_fs(f->c)->trash > 0, 1);
    /* 正在录的删不了 */
    f->sv.rec_on = true; PN_COPY(f->sv.rec_id, "r261120-0200-0002"); RPC_ERR(f, "fs_remove", "{\"kind\":\"rec\",\"ids\":[\"r261120-0200-0002\"]}", "recording"); f->sv.rec_on = false;
    /* 回收站：看、放回、彻底删 */
    r = t_get(f, "fs_list", "{\"kind\":\"trash\",\"limit\":16}"); CHECK_INT(t_len(r, "items"), 2); a = t_i(r, "items", 0); int64_t exp = (int64_t)pn_jn(a, "expire", 0); CHECK(exp > f->epoch / 1000 + 7 * 86400 - 10 && exp <= f->epoch / 1000 + 7 * 86400); CHECK_STR(pn_js(a, "kind", ""), "trash"); cJSON_Delete(r);
    RPC_ERR(f, "fs_restore", "{\"ids\":[]}", "bad_field:ids"); RPC_ERR(f, "fs_restore", "{\"ids\":[\"a b\"]}", "bad_field:ids");
    r = t_get(f, "fs_restore", "{\"ids\":[\"r261120-0400-0004\",\"r-nope\"]}"); CHECK_INT((int)pn_jn(r, "n", 0), 1); cJSON_Delete(r); fake_run(f, 2000);
    CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/r261120-0400-0004/seg_0001.opus")); CHECK_INT(t_fs_n(f, "trash"), 1); CHECK(pn_lib_find(f->c, "r261120-0400-0004")); CHECK_INT(pn_lib_find(f->c, "r261120-0400-0004")->audio, PNE_AUDIO_WHERE_CLIP);
    r = t_get(f, "fs_remove", "{\"kind\":\"trash\",\"ids\":[\"r261120-0300-0003\",\"r261120-0400-0004\"]}"); CHECK_INT((int)pn_jn(r, "n", 0), 1); CHECK((int)pn_jn(r, "freed_kb", 0) > 0); cJSON_Delete(r); fake_run(f, 2000); CHECK_INT(t_fs_n(f, "trash"), 0); CHECK(pn_lib_find(f->c, "r261120-0400-0004"));
    /* hard：不经过回收站 */
    r = t_get(f, "fs_remove", "{\"kind\":\"rec\",\"ids\":[\"r261120-0400-0004\"],\"hard\":true}"); CHECK_INT((int)pn_jn(r, "n", 0), 1); cJSON_Delete(r); fake_run(f, 2000); CHECK_INT(t_fs_n(f, "trash"), 0); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/r261120-0400-0004")); CHECK(!lib_get(f->c, "r261120-0400-0004"));
    fake_free(f);
}

PN_TEST(files_page_trash)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1, .title = "产品评审" }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 90000, .title = "周会" });
    files(f, PNE_FS_KIND_REC); CHECK_INT(fake_m(f)->nav.page, PN_PG_FILES); const pn_list_vm_t *v = lst(f);
    CHECK_STR(v->title, "录音"); CHECK_STR(v->sub, "2 条"); CHECK_INT(v->n, 2); CHECK_STR(v->rows[0].title, "产品评审"); CHECK_STR(v->rows[0].sub, "13:05 · 00:06 · 只在背夹"); CHECK_INT(v->rows[0].tone, PN_TONE_WARN); CHECK_STR(v->rows[1].sub, "昨天 13:05 · 00:06 · 只在背夹"); CHECK_INT(v->rows[0].arg, -PN_IN_REC_OPEN); CHECK(!v->main.on);
    /* 长按或菜单删一条：先问 */
    fake_in(f, PN_IN_FS_DELETE, 0, 0, A1); CHECK_STR(f->sv.confirm_title, "删掉这条？"); CHECK_STR(f->sv.confirm_body, "产品评审"); fake_answer(f, true); fake_run(f, 2000); CHECK_STR(lst(f)->sub, "1 条"); CHECK_INT(t_fs_n(f, "trash"), 1);
    files(f, PNE_FS_KIND_TRASH); v = lst(f); CHECK_STR(v->title, "最近删除"); CHECK_INT(v->n, 1); CHECK_STR(v->rows[0].sub, "13:05 · 还剩 7 天"); CHECK_STR(v->foot, "点一条可以放回去，7 天后自动清掉"); CHECK(v->main.on); CHECK_STR(v->main.label, "全部清掉"); CHECK(v->main.danger);
    tap(f, &v->rows[0]); CHECK_STR(f->sv.confirm_title, "放回去？"); CHECK_STR(f->sv.confirm_body, "产品评审"); fake_answer(f, true); fake_run(f, 500); v = lst(f); CHECK_INT(v->n, 0); CHECK_STR(v->foot, "放回去了"); fake_run(f, 4500); CHECK_STR(lst(f)->foot, "删掉的记录在这里留 7 天"); CHECK(!lst(f)->main.on);
    CHECK(!fake_gesture(f, PN_G_LEFT, 50)); CHECK(pn_lib_find(f->c, A1));                         /* 空的时候左键没人要 */
    RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); RPC_OK(f, "rec_remove", "{\"id\":\"" A2 "\"}"); fake_run(f, 2000); CHECK_INT(lst(f)->n, 2); CHECK(fake_gesture(f, PN_G_LEFT, 50)); CHECK_STR(f->sv.confirm_title, "全部清掉？"); CHECK_STR(f->sv.confirm_body, "2 条记录会彻底删掉，找不回来。手机里的不受影响。"); fake_answer(f, true); fake_run(f, 3000);
    CHECK_INT(lst(f)->n, 0); CHECK_INT(t_fs_n(f, "trash"), 0); CHECK(!lib_get(f->c, A1)); CHECK(!lib_get(f->c, A2));
    fake_free(f);
}

/* 放满 7 天自己清；没对过时的先不算天数，对好时间再开始数 */
PN_TEST(trash_expires)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); fake_run(f, 2000); CHECK_INT(t_fs_n(f, "trash"), 1);
    fake_run(f, 6 * 86400000LL); CHECK_INT(t_fs_n(f, "trash"), 1); files(f, PNE_FS_KIND_TRASH); CHECK_HAS(lst(f)->rows[0].sub, "还剩 1 天");
    fake_run(f, 86400000LL); CHECK_INT(t_fs_n(f, "trash"), 1); fake_in(f, PN_IN_GO, PN_PG_FILES, 0, "trash"); CHECK_HAS(lst(f)->rows[0].sub, "今天清掉");
    fake_run(f, 10 * 3600000LL); CHECK_INT(t_fs_n(f, "trash"), 0); CHECK(!lib_get(f->c, A1)); CHECK_INT(lst(f)->n, 0);          /* 当天夜里过 0 点时清 */
    fake_free(f);
    f = fake_new(NULL); f->epoch_ok = false; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000);
    pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = "r0-7-00a1", .segs = 1 }, NULL); r.clock = false; r.start = 0; pn_lib_put(f->c, &r); fake_run(f, 1000);
    RPC_OK(f, "rec_remove", "{\"id\":\"r0-7-00a1\"}"); fake_run(f, 2000); CHECK_INT(t_fs_n(f, "trash"), 1); CHECK(fake_fs_has(f, PN_VOL_SD, "trash/1_r0-7-00a1/seg_0001.opus"));
    fake_run(f, 8 * 86400000LL); CHECK_INT(t_fs_n(f, "trash"), 1);
    files(f, PNE_FS_KIND_TRASH); CHECK_HAS(lst(f)->rows[0].sub, "7 天后清掉");
    fake_time(f, 2026, 12, 5, 9, 0); fake_run(f, 2000); CHECK_INT(t_fs_n(f, "trash"), 1); CHECK_HAS(lst(f)->rows[0].sub, "还剩 7 天");
    fake_run(f, 7 * 86400000LL); CHECK_INT(t_fs_n(f, "trash"), 1); fake_run(f, 16 * 3600000LL); CHECK_INT(t_fs_n(f, "trash"), 0);
    fake_free(f);
}

PN_TEST(export_and_log_files)
{
    fake_t *f = t_boot(); const char *e; size_t n;
    fake_fs_put(f, PN_VOL_SD, "export/minutes_1126.docx", "0123456789", 10); fake_fs_put(f, PN_VOL_SD, "export/.hide", "x", 1); fake_fs_put(f, PN_VOL_SD, "export/带中文.txt", "x", 1); f->epoch += 5000;
    fake_fs_put(f, PN_VOL_SD, "export/b.txt", "abc", 3); fake_fs_put(f, PN_VOL_SD, "log/d1.txt", "log!", 4);
    cJSON *r = t_get(f, "fs_list", "{\"kind\":\"export\",\"limit\":16}"); CHECK_INT(t_len(r, "items"), 2); CHECK_STR(pn_js(t_i(r, "items", 0), "id", ""), "b.txt"); CHECK_INT((int)pn_jn(t_i(r, "items", 0), "bytes", 0), 3); CHECK_INT((int64_t)pn_jn(t_i(r, "items", 0), "expire", 0) - (int64_t)pn_jn(t_i(r, "items", 0), "at", 0), 86400); cJSON_Delete(r);
    r = t_get(f, "fs_list", "{\"kind\":\"export\",\"limit\":1}"); CHECK_STR(pn_js(r, "next", ""), "b.txt"); cJSON_Delete(r); r = t_get(f, "fs_list", "{\"kind\":\"export\",\"limit\":1,\"cursor\":\"b.txt\"}"); CHECK_STR(pn_js(t_i(r, "items", 0), "id", ""), "minutes_1126.docx"); CHECK(!t_at(r, "next")); cJSON_Delete(r); RPC_ERR(f, "fs_list", "{\"kind\":\"export\",\"limit\":1,\"cursor\":\"zz\"}", "not_found");
    /* 取路径：只给这个目录里的名字，拼不出别的地方 */
    pn_xfer_file_t x; CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_EXPORT, "minutes_1126.docx", "", &x), PN_OK); CHECK_STR(x.path, "export/minutes_1126.docx"); CHECK_INT(x.size, 10); CHECK_INT(x.vol, PN_VOL_SD); CHECK(!x.mem);
    CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_LOG, "d1.txt", "", &x), PN_OK); CHECK_STR(x.path, "log/d1.txt");
    static const char *const EVIL[] = { "../rec/x", "..", ".", "", "a/b", "/etc", "a\\b", "c:d", "a b", "带中文.txt", "0123456789012345678901234567890123456789012345678" };
    for (size_t i = 0; i < PN_ARRAY_LEN(EVIL); i++) { CHECK(fake_xfer_path(f, PNE_XFER_SRC_EXPORT, EVIL[i], "", &x) != PN_OK); CHECK(fake_xfer_path(f, PNE_XFER_SRC_LOG, EVIL[i], EVIL[i], &x) != PN_OK); }
    /* 页面和删除 */
    open_sto(f); CHECK_STR(ROW(sto(f), "export")->sub, "24 小时后自动清掉"); files(f, PNE_FS_KIND_EXPORT); CHECK_INT(lst(f)->n, 2); CHECK_STR(lst(f)->rows[0].title, "b.txt"); CHECK_STR(lst(f)->rows[1].value, "1 KB");
    tap(f, &lst(f)->rows[0]); CHECK_STR(f->sv.confirm_title, "删掉这个文件？"); fake_answer(f, true); fake_run(f, 500); CHECK(!fake_fs_has(f, PN_VOL_SD, "export/b.txt")); CHECK_INT(lst(f)->n, 1); CHECK_STR(lst(f)->foot, "删掉了");
    RPC_ERR(f, "fs_remove", "{\"kind\":\"log\",\"ids\":[\"../rec\"]}", "bad_field:ids"); r = fake_rpc(f, "fs_remove", "{\"kind\":\"log\",\"ids\":[\"d1.txt\",\"d2.txt\"]}", &e); CHECK_STR(e, "ok"); CHECK_INT((int)pn_jn(r, "n", 0), 1); cJSON_Delete(r); CHECK(!fake_fs_has(f, PN_VOL_SD, "log/d1.txt"));
    /* 24 小时后自己没了；名字不规矩的不认也不删 */
    fake_run(f, 86400000LL + 180000); CHECK(!fake_fs_has(f, PN_VOL_SD, "export/minutes_1126.docx")); CHECK(fake_fs_get(f, PN_VOL_SD, "export/.hide", &n)); CHECK_INT(pn_fs(f->c)->export, 0);
    fake_free(f);
}

/* ==================== 清空、关机、反复 ==================== */

static void no_trace_of_user(fake_t *f)
{
    for (size_t i = 0; i < 4; i++) { static const char *const D[] = { "rec", "trash", "export", "log" }; CHECK_INT(t_fs_n(f, D[i]), 0); }
    CHECK_INT(fake_fs_has(f, PN_VOL_DATA, "lib/i00.json"), 0); CHECK_INT(fake_fs_has(f, PN_VOL_DATA, "lib/s00.json"), 0);
    CHECK(!pn_lib_last(f->c, -1)); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->sv.n_no_sleep, 0);
}

PN_TEST(wipe_clears_everything)
{
    for (int how = 0; how < 5; how++) {
        fake_t *f = t_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 90000 }); RPC_OK(f, "rec_remove", "{\"id\":\"" A2 "\"}"); fake_fs_put(f, PN_VOL_SD, "log/d1.txt", "x", 1); fake_run(f, 3000);
        CHECK(fake_fs_has(f, PN_VOL_DATA, "lib/i00.json"));
        if (how == 1) { f->usb_attached = true; RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 500); CHECK(f->usb_drive); }       /* 电脑正用着 */
        if (how == 2) fake_fs_fail(f, PN_VOL_SD, FK_FORMAT, 0, 10, PN_E_IO, false);                                                                          /* 格式化不成：逐个删 */
        if (how == 3) { RPC_OK(f, "fs_check", "{}"); f->lane[PN_LANE_SD].again = 5; }                                                                        /* 检查到一半、线程正忙 */
        if (how == 4) fake_run(f, 12000);                                                                                                                  /* 盘断着电 */
        pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK(!pn_lib_last(f->c, -1)); CHECK_INT(f->sv.n_settling > 0, how == 2 || how == 3);
        fake_run(f, 40000); CHECK(!f->usb_drive); no_trace_of_user(f);
        if (how != 2) CHECK(pn_fs(f->c)->st == PNE_FS_STATE_OFF); CHECK_INT(pn_fs(f->c)->rec, 0); CHECK_INT(pn_fs(f->c)->unsynced, 0);
        if (how == 2) { fake_run(f, 2000); CHECK(pn_fs(f->c)->st == PNE_FS_STATE_OFF); }
        fake_reboot(f); fake_run(f, 3000); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(!pn_lib_last(f->c, -1));
        fake_free(f);
    }
}

PN_TEST(power_off_unmounts)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); CHECK(mounted(f));
    f->lane[PN_LANE_SD].hold = true; pn_power_off(f->c, PN_OFF_USER); fake_run(f, 500); CHECK_INT(f->sv.n_settling, 1); CHECK(mounted(f)); f->lane[PN_LANE_SD].hold = false; fake_run(f, 2000); CHECK(!mounted(f)); CHECK_INT(f->sv.n_settling, 0);
    fake_run(f, 60000); CHECK(!mounted(f)); fake_free(f);
    /* 录音还没收好：等它；一直不好也不超过 7 秒 */
    f = t_boot(); f->sv.rec_idle = false; pn_power_off(f->c, PN_OFF_USER); fake_run(f, 3000); CHECK(mounted(f)); CHECK(f->sv.n_settling > 0); f->sv.rec_idle = true; fake_run(f, 300); CHECK(!mounted(f)); CHECK_INT(f->sv.n_settling, 0); fake_free(f);
    f = t_boot(); f->sv.rec_idle = false; pn_power_off(f->c, PN_OFF_USER); fake_run(f, 7200); CHECK_INT(f->sv.n_settling, 0); f->sv.rec_idle = true; fake_free(f);
    /* 电脑正用着盘时关机：先收回来 */
    f = t_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 300); CHECK(f->usb_drive); pn_power_off(f->c, PN_OFF_USER); fake_run(f, 1000); CHECK(!f->usb_drive); CHECK_INT(f->sv.n_settling, 0); fake_free(f);
}

PN_TEST(hundred_rounds)
{
    fake_t *f = t_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); int x = 0, files0 = f->open_files;
    for (int i = 0; i < 100; i++) {
        pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, i % 3 ? 300 : 11000);
        RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, i % 5 != 0); fake_run(f, 200); CHECK_INT(f->usb_drive, i % 5 != 0);
        RPC_OK(f, "usb_drive", "{\"on\":false}"); fake_run(f, 100); CHECK(!f->usb_drive);
        if (i % 10 == 0) { for (int k = 0; k < 3; k++) pn_sd_fault(f->c, PN_E_IO); fake_run(f, 700000); }
        fake_push_clear(f);
    }
    fake_run(f, 12000);
    CHECK(!mounted(f)); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->open_files, files0); CHECK(!f->sv.notice_on); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OFF); CHECK_INT(f->fs_ops[FK_FORMAT], 0); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP);
    fake_free(f);
}

/* 格式化、检查、清理做到一半断电：开机后自己能接着用，绝不自己格式化 */
PN_TEST(power_cut_mid_work)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 2, .start = T0 - 90000 }); ack_all(f, A2, 2); fake_run(f, 35000);
        f->lane[PN_LANE_SD].hold = true; RPC_OK(f, "fs_check", "{\"repair\":true}"); fake_answer(f, true); fake_run(f, 100); fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); fake_run(f, 3000);
        CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(!f->sv.confirm_on); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP); CHECK_INT(pn_lib_find(f->c, A2)->acked, 2);
        /* 要清的已经定了、还没动手就断电：开机后接着清，文字留着 */
        f->lane[PN_LANE_SD].hold = true; cJSON *r = t_get(f, "fs_clean", "{\"dry\":false}"); cJSON_Delete(r); fake_run(f, 2000); fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); fake_run(f, 8000);
        CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/seg_0001.opus")); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A2 "/index.jsonl")); CHECK(fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1 "/seg_0001.opus")); CHECK_INT(pn_lib_find(f->c, A2)->audio, PNE_AUDIO_WHERE_PHONE);
        CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->fs_ops[FK_FORMAT], 0);
        fake_free(f);
    }
}

/* 没连手机、没绑定：自己照样管盘；连上后 fs_stat 能问到 */
PN_TEST(offline_and_unbound)
{
    fake_t *f = fake_new(NULL); f->sv.linked = false; f->sv.bound = false; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000);
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK_INT(f->sv.n_push, 0);
    int x = 0; for (int i = 0; i < 6; i++) { f->sv.rec_on = i == 5; pn_sd_fault(f->c, PN_E_IO); fake_run(f, 100); } f->sv.rec_on = false; pn_sd_job(f->c, j_work, j_done, &x); fake_run(f, 1000); CHECK_INT(f->sv.n_push, 0);
    f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); fake_run(f, 500); cJSON *r = t_get(f, "fs_stat", "{}"); CHECK_STR(pn_js(t_at(r, "info"), "st", ""), "ok"); cJSON_Delete(r);
    fake_free(f);
}

PN_MAIN()
