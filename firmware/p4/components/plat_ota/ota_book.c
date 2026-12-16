#include "ota_book.h"

static uint32_t down(uint32_t x) { return x & ~(OTA_BLK - 1); }
static uint32_t up(uint32_t x) { return down(x + OTA_BLK - 1); }

uint32_t ota_book_begin(ota_book_t *b, const ota_mark_t *saved, uint32_t addr, uint32_t size, uint32_t want)
{
    uint32_t have = 0;
    if (b->m.addr == addr && b->m.size == size) have = b->got;                  /* 只是断了线，没重启过 */
    else if (saved->addr == addr && saved->size == size) have = saved->done;
    uint32_t at = want >= have ? have : down(want);
    *b = (ota_book_t){ .m = { addr, size, down(at) }, .got = at, .erased = up(at) };
    return at;
}

uint32_t ota_book_erase(const ota_book_t *b, size_t n)
{
    uint32_t need = up(b->got + (uint32_t)n);
    return need > b->erased ? need - b->erased : 0;
}

bool ota_book_wrote(ota_book_t *b, size_t n)
{
    b->got += (uint32_t)n;
    b->erased = up(b->got);
    bool due = down(b->got) > b->m.done;
    b->m.done = down(b->got);
    return due;
}
