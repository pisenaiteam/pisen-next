/* http_url.h —— 网址处理。纯 C。 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* 跳转后的网址。loc 可以是完整网址、//主机/…、/路径、?查询、相对路径。
 * 装不下：PN_E_TOOBIG；不是 http(s)，或者要从 https 跳到 http：PN_E_LINK */
int http_url_next(char *out, size_t cap, const char *cur, const char *loc);

/* 协议、主机、端口都一样。不一样就不许把鉴权头带过去 */
bool http_url_same_origin(const char *a, const char *b);

/* 写日志用：去掉 ?、# 以后的东西，也去掉 用户名:密码@ */
void http_url_log(char *out, size_t cap, const char *url);
