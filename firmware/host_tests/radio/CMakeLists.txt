pn_add_test(radio_rl SRCS test_radio_rl.c ${FW}/core/src/link/pn_radio_rl.c ${FW}/common/src/pn_rl.c
            INCS ${FW}/core/src/link)
set(PLAT_RADIO ${FW}/p4/components/plat_radio)
pn_add_test(radio_util SRCS test_radio_util.c ${PLAT_RADIO}/radio_util.c INCS ${PLAT_RADIO})
