#pragma once

#include "win_common.hpp"

namespace pebble {

[[nodiscard]] Result<> register_shell_integration();
[[nodiscard]] Result<> unregister_shell_integration();

}  // namespace pebble
