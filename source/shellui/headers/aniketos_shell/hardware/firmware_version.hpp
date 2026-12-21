#pragma once

#include "external_symbols.hpp"

#include <string>

namespace AniketosShell::Firmware {

bool Read(OrbisKernelSwVersion &out);

std::string Short(const OrbisKernelSwVersion &firmware);

}
