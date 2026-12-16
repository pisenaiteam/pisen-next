idf_component_register(
    SRCS "ble.c" "gatt.c" "tap.c" "adv_data.c" "txq.c" "hci_ledger.c" "guard.c"
    INCLUDE_DIRS "include"
    REQUIRES rl bt
    PRIV_REQUIRES ancs nvs_flash esp_timer)

# 见 tap.h
foreach(f ble_transport_to_hs_evt_impl ble_transport_to_hs_acl_impl ble_transport_to_ll_acl_impl)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${f}")
endforeach()
