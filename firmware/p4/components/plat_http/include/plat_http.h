/*
 * plat_http.h —— 一次性的 HTTP(S) 请求（pn_port_t.http）。只在工作线程里调，会堵到做完。
 *
 * 返回 PN_OK = 收到了完整的应答，不管状态码是多少；应答正文末尾补了一个 0，方便当字符串用。
 *   PN_E_LINK     连不上、证书不对、半路断了、跳转太多次、要从 https 跳到 http
 *   PN_E_TIMEOUT  连上了，但超过 timeout_ms 没有动静（是「多久没进展」，不是总时长：上传一段录音要多久说不准）
 *   PN_E_TOOBIG   应答超过 PLAT_HTTP_BODY_MAX，或者网址太长
 *   PN_E_NOTFOUND 要上传的文件打不开
 *   PN_E_IO       上传的文件读到一半出错
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PLAT_HTTP_BODY_MAX   (256 * 1024)  /* 应答正文上限，放 PSRAM。够不够待联调定 */
#define PLAT_HTTP_TIMEOUT_MS 15000         /* 请求里 timeout_ms 填 0 时用。待联调定 */
#define PLAT_HTTP_HOPS       5             /* 最多跟几次跳转 */
#define PLAT_HTTP_URL_MAX    2048          /* 对象存储的签名网址很长 */

esp_err_t plat_http_init(void);            /* 只管日志，什么时候调都行。发 HTTPS 之前要调过 plat_crypto_init */
int plat_http_do(void *ctx, const pn_http_req_t *req, pn_http_rsp_t *rsp);

#ifdef __cplusplus
}
#endif
