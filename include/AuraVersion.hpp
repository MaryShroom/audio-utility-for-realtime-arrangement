#pragma once

#include <string_view>

#ifndef AURA_VERSION_STR
#define AURA_VERSION_STR "Unknown"
#endif

namespace aura {

inline constexpr std::string_view kVersionStr = AURA_VERSION_STR;

[[nodiscard]] inline constexpr std::string_view versionString() noexcept {
    return kVersionStr;
}

} // namespace aura
