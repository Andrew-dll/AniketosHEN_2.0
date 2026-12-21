#pragma once

#include "memdbg/types.hpp"

#include <memory>

namespace memdbg {

std::unique_ptr<ProcessSource> make_console_process_source();

}
