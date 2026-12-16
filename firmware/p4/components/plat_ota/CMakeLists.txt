idf_component_register(SRCS "plat_ota.c" "ota_book.c" "ota_c6.c" INCLUDE_DIRS "include"
                       REQUIRES plat_common PRIV_REQUIRES plat_store plat_crypto app_update esp_partition)

# 工程里有 plat_radio（esp_hosted 由它带进来）才编真的转发；没有（比如存储的测试工程）时升级 C6 返回 PN_E_UNSUPPORTED
idf_build_get_property(comps BUILD_COMPONENTS)
if(plat_radio IN_LIST comps)
    idf_component_optional_requires(PRIVATE plat_radio esp_hosted espressif__esp_hosted)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PLAT_OTA_HOSTED=1)
endif()
