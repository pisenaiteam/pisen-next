idf_component_register(SRCS "plat_jobs.c" "jobs_book.c" INCLUDE_DIRS "include"
                       REQUIRES plat_common PRIV_REQUIRES freertos)
