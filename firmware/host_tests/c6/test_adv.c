/* 广播拼包：逐字节对照 docs/02-协议.md 1.1 */
#include "pn_test.h"
#include "adv_data.h"
#include "ancs_uuid.h"
#include "pn_uuid.h"

PN_TEST(adv_packet_bytes)
{
    uint8_t out[ADV_MAX];
    const uint8_t tail[2] = { 0x4E, 0x1A };
    CHECK_INT(adv_build(out, 0x05, tail), 31);
    const uint8_t want[31] = {
        0x02, 0x01, 0x06,
        0x11, 0x07, 0x51, 0x51, 0x74, 0x1D, 0x29, 0xA4, 0x84, 0x9F, 0x1E, 0x45, 0x9B, 0x27, 0xC4, 0x3F, 0x79, 0x5B,
        0x09, 0xFF, 0xFF, 0xFF, 0x01, 0x05, 0x4E, 0x1A, 0x00, 0x00,
    };
    CHECK_MEM(out, want, 31);
}

PN_TEST(scan_response_bytes)
{
    uint8_t out[ADV_MAX];
    CHECK_INT(adv_build_rsp(out, "PISEN 4E1A"), 30);
    const uint8_t want[30] = {
        0x11, 0x15, 0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4, 0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79,
        0x0B, 0x09, 'P', 'I', 'S', 'E', 'N', ' ', '4', 'E', '1', 'A',
    };
    CHECK_MEM(out, want, 30);
}

PN_TEST(name_at_and_over_the_limit)
{
    uint8_t out[ADV_MAX];
    CHECK_INT(adv_build_rsp(out, "12345678901"), 31);       /* 11 个字符正好放满 */
    CHECK_INT(out[19], 0x09);
    CHECK_INT(adv_build_rsp(out, "123456789012"), 31);      /* 放不下：截短，类型改成「短名字」 */
    CHECK_INT(out[18], 12);
    CHECK_INT(out[19], 0x08);
    CHECK_MEM(out + 20, "12345678901", 11);
    CHECK_INT(adv_build_rsp(out, ""), 18);
}

/* 编号和 docs/02 第 1 节的文本写法一致（空口上是反过来的） */
static void uuid_text(const uint8_t u[16], char out[37])
{
    snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             u[15], u[14], u[13], u[12], u[11], u[10], u[9], u[8], u[7], u[6], u[5], u[4], u[3], u[2], u[1], u[0]);
}

PN_TEST(uuids_match_the_protocol_doc)
{
    char t[37];
    const uint8_t bind[16] = { PN_UUID_BIND(PN_UUID_BIND_SVC) };
    uuid_text(bind, t);
    CHECK_STR(t, "5b793fc4-279b-451e-9f84-a4291d745151");
    const uint8_t state[16] = { PN_UUID_BIND(PN_UUID_BIND_STATE) };
    uuid_text(state, t);
    CHECK_STR(t, "5b793fc9-279b-451e-9f84-a4291d745151");
    const uint8_t data[16] = { PN_UUID_DATA(PN_UUID_DATA_SVC) };
    uuid_text(data, t);
    CHECK_STR(t, "f96b58dd-c6a0-46cf-9be8-b2db56bf9c65");
    const uint8_t bulk[16] = { PN_UUID_DATA(PN_UUID_BULK_TX) };
    uuid_text(bulk, t);
    CHECK_STR(t, "f96b58e1-c6a0-46cf-9be8-b2db56bf9c65");
}

/* 和苹果规格里的写法一致 */
PN_TEST(ancs_uuids_match_the_spec)
{
    char t[37];
    const uint8_t svc[16] = { ANCS_UUID_SVC }, notif[16] = { ANCS_UUID_NOTIF };
    const uint8_t ctrl[16] = { ANCS_UUID_CTRL }, data[16] = { ANCS_UUID_DATA };
    uuid_text(svc, t);
    CHECK_STR(t, "7905f431-b5ce-4e99-a40f-4b1e122d00d0");
    uuid_text(notif, t);
    CHECK_STR(t, "9fbf120d-6301-42d9-8c58-25e699a21dbd");
    uuid_text(ctrl, t);
    CHECK_STR(t, "69d1d8f3-45e1-49a8-9821-9bbdfdaad9d9");
    uuid_text(data, t);
    CHECK_STR(t, "22eac6e9-24d6-4bb5-be44-b36ace7c7bfb");
}

PN_MAIN()
