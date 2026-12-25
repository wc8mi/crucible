// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The typed codeplug answers (codeplug_result.h) of a test's own stubs, from the plain value a stub has: a bool, a
// length (below 0: not there) or a number (0: none), and a write that worked or failed.
#ifndef CP_STUB_H
#define CP_STUB_H

#include <stdbool.h>
#include "codeplug/codeplug_result.h"

static inline cp_got_t stub_bool(bool there) { return there ? cp_got(1) : cp_not_there(); }
static inline cp_got_t stub_len(int32_t len) { return len >= 0 ? cp_got(len) : cp_not_there(); }
static inline cp_got_t stub_num(int32_t n) { return n != 0 ? cp_got(n) : cp_not_there(); }
// A read that worked and gave v
static inline bool got_is(int32_t v, cp_got_t g) { return cp_good(g) && cp_value(g) == v; }
static inline cp_put_t stub_put(bool ok) { return cp_put(ok ? CP_DONE : CP_NOT_SAVED); }

#endif
