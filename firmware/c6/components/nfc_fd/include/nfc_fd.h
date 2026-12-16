/* nfc_fd.h —— NFC 场检测（NT3H2111 的 FD 脚，GPIO3，低 = 有手机靠近）。变化时报 E_NFC_FD。 */
#pragma once

void nfc_fd_init(void);
