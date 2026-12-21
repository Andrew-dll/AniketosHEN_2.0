#pragma once

#include <string>

namespace X5Guard {

enum class Shield { PsnBlocker };

bool Enabled(Shield shield);

void Report(Shield shield, const char *event, const std::string &detail);

unsigned BlockedCount();
std::string LastBlocked();

}
