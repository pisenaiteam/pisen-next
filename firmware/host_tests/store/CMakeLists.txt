# P4 存储这一摊里能在电脑上测的纯逻辑。跑法：tools/host_test.sh store
set(P4 ${FW}/p4/components)
pn_add_test(store_logic
    SRCS test_store.c ${P4}/plat_store/store_path.c ${P4}/plat_store/store_err.c ${P4}/plat_store/sd_guard.c
         ${P4}/plat_jobs/jobs_book.c ${P4}/plat_ota/ota_book.c ${P4}/plat_http/http_url.c
    INCS stub ${P4}/plat_store ${P4}/plat_store/include ${P4}/plat_jobs/include ${P4}/plat_ota ${P4}/plat_http)
# 上板测试用的标准向量，先拿 OpenSSL 验一遍没抄错
find_package(OpenSSL REQUIRED)
pn_add_test(store_vectors
    SRCS test_vectors.c ${FW}/host_common/host_crypto.c
    INCS ${FW}/host_common ${FW}/p4/test_apps/store/main
    LIBS OpenSSL::Crypto)
