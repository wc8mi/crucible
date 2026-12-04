// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// HOST TEST DOUBLE: MMDVMHost's Log.h includes nlohmann/json only to declare WriteJSON(..., nlohmann::json&), which
// the oracle never calls. A declaration of the type is all it needs, so the YSF oracle builds without the library.
#pragma once
namespace nlohmann {
class json;
}
