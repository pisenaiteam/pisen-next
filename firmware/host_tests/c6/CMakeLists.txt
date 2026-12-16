# C6 固件里不依赖芯片的那部分逻辑
set(C6 ${FW}/c6/components)
set(RL ${FW}/common/src/pn_rl.c)
pn_add_test(test_c6_adv   SRCS test_adv.c ${C6}/ble/adv_data.c INCS ${C6}/ble ${C6}/ancs/include)
pn_add_test(test_c6_txq   SRCS test_txq.c ${C6}/ble/txq.c ${C6}/ble/hci_ledger.c INCS ${C6}/ble)
pn_add_test(test_c6_guard SRCS test_guard.c ${C6}/ble/guard.c INCS ${C6}/ble)
pn_add_test(test_c6_link  SRCS test_link.c ${C6}/rl/park.c ${C6}/rl/p4_link.c ${RL} INCS ${C6}/rl)
pn_add_test(test_c6_ancs  SRCS test_ancs.c ${C6}/ancs/ancs_proto.c INCS ${C6}/ancs)
pn_add_test(test_c6_alarm SRCS test_alarm.c ${C6}/timekeep/alarm_tab.c INCS ${C6}/timekeep)
