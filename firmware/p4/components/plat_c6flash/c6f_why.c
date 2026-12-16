#include "c6f_why.h"

static const struct { int8_t err; bool over; const char *text; } T[C6F_WHY_COUNT] = {
#define X(name, err, over, text) [C6F_##name] = { err, over, text },
    C6F_WHYS(X)
#undef X
};

int c6f_err(c6f_why_t w) { return T[w].err; }
bool c6f_over(c6f_why_t w) { return T[w].over; }
const char *c6f_text(c6f_why_t w) { return T[w].text; }
