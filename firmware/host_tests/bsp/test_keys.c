#include "pn_test.h"
#include "bl_keys.h"

#define L 1
#define R 2
#define AI 4

typedef struct { bl_keys_t s; int64_t t; bl_key_ev_t ev[16]; int n; } rig_t;

static void feed(rig_t *r, uint8_t mask, int ms)
{
    for (int i = 0; i < ms; i += 5) {
        r->t += 5;
        r->n += bl_keys_step(&r->s, mask, r->t, r->ev + r->n);
    }
}

static void ready(rig_t *r)
{
    *r = (rig_t){ 0 };
    bl_keys_init(&r->s);
    feed(r, 0, 100);
    CHECK_INT(r->n, 0);
}

PN_TEST(press_and_release_carry_edge_time)
{
    rig_t r;
    ready(&r);
    feed(&r, L, 100);                          /* 105 ms 那次采样第一次看到低 */
    REQUIRE(r.n == 1);
    CHECK_INT(r.ev[0].key, PN_KEY_LEFT);
    CHECK(r.ev[0].down);
    CHECK_INT(r.ev[0].t_ms, 105);
    CHECK(bl_keys_down(&r.s, PN_KEY_LEFT));
    feed(&r, 0, 50);
    REQUIRE(r.n == 2);
    CHECK(!r.ev[1].down);
    CHECK_INT(r.ev[1].t_ms, 205);
    CHECK(!bl_keys_down(&r.s, PN_KEY_LEFT));
}

PN_TEST(bounce_is_filtered)
{
    rig_t r;
    ready(&r);
    for (int i = 0; i < 10; i++) {
        feed(&r, L, 15);                       /* 每次都不到 20 ms */
        feed(&r, 0, 5);
    }
    CHECK_INT(r.n, 0);
    feed(&r, L, 15);
    feed(&r, L, 10);
    REQUIRE(r.n == 1);
    CHECK_INT(r.ev[0].t_ms, r.t - 20);         /* 从最后一次稳定下来的起点算 */
    feed(&r, 0, 15);                           /* 松一下又按住：不算松手 */
    feed(&r, L, 50);
    CHECK_INT(r.n, 1);
}

PN_TEST(exact_20ms)
{
    bl_keys_t s;
    bl_key_ev_t ev[PN_KEY_COUNT];
    bl_keys_init(&s);
    bl_keys_step(&s, 0, 0, ev);
    CHECK_INT(bl_keys_step(&s, 0, 49, ev), 0);
    CHECK(!bl_keys_settled(&s, 0));
    bl_keys_step(&s, 0, 50, ev);
    CHECK(bl_keys_settled(&s, 0));
    CHECK_INT(bl_keys_step(&s, AI, 100, ev), 0);
    CHECK_INT(bl_keys_step(&s, AI, 119, ev), 0);
    CHECK(!bl_keys_settled(&s, AI));
    CHECK_INT(bl_keys_step(&s, AI, 120, ev), 1);
    CHECK(bl_keys_settled(&s, AI));
    CHECK_INT(ev[0].key, PN_KEY_AI);
    CHECK_INT(ev[0].t_ms, 100);
}

PN_TEST(power_on_press_is_not_a_key)
{
    rig_t r = { 0 };
    bl_keys_init(&r.s);
    feed(&r, L, 3000);                         /* 开机时一直按着左键 */
    CHECK_INT(r.n, 0);
    CHECK(!bl_keys_down(&r.s, PN_KEY_LEFT));
    feed(&r, L | R, 100);                      /* 左键没松，右键早就松开过，照样认 */
    REQUIRE(r.n == 1);
    CHECK_INT(r.ev[0].key, PN_KEY_RIGHT);
    feed(&r, 0, 100);
    REQUIRE(r.n == 2);                         /* 只有右键的松开；左键那次松手不报 */
    CHECK_INT(r.ev[1].key, PN_KEY_RIGHT);
    feed(&r, L, 100);
    REQUIRE(r.n == 3);                         /* 从这次起算数 */
    CHECK_INT(r.ev[2].key, PN_KEY_LEFT);
    CHECK(r.ev[2].down);
}

PN_TEST(three_keys_at_once)
{
    rig_t r;
    ready(&r);
    feed(&r, L | R | AI, 30);
    CHECK_INT(r.n, 3);
    feed(&r, R, 30);
    REQUIRE(r.n == 5);
    CHECK(!r.ev[3].down && !r.ev[4].down);
    CHECK(bl_keys_down(&r.s, PN_KEY_RIGHT));
}

PN_MAIN()
