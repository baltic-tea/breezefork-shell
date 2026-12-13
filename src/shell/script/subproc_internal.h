#pragma once

#include "shell/script/binding_types.hpp"
#include <cstdint>
#include <string>

namespace mb_shell::detail {
js::subproc_result_data run_subproc_with_timeout(const std::string &cmd,
                                                 uint32_t timeout_ms);
}  // namespace mb_shell::detail
