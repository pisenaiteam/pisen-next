#include "fake.h"
PN_TEST(boot) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); CHECK(!pn_ota_on(f->c)); fake_free(f); }
PN_MAIN()
