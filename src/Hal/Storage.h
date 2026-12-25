// Persists the whole project to SPIFFS (single file, CRC-checked, atomic replace).
#pragma once
#include "../Core/Types.h"

namespace gb {
namespace storage {

bool load(Project& out);          // false if missing/corrupt (out untouched)
bool save(const Project& in);     // true on success
void erase();

} // namespace storage
} // namespace gb
