/* store_err.h —— 把 errno、esp_err_t 换成 pn_err_t。纯 C。plat_ota、plat_http 也用。 */
#pragma once

int store_err_errno(int e);
int store_err_esp(int e);
