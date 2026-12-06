#pragma once

#include <stdint.h>

// Large: for rows as tall as a thumbnail. Only Windows fetches a different image for it: elsewhere an icon has every resolution.
enum class IconSize : uint8_t { Small, Large };
