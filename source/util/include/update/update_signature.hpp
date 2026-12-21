#pragma once

#include <aniketos/update_manifest.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace aniketos::update {

std::string signed_message(std::string_view version, std::uint64_t size,
                           std::string_view sha256);

bool signature_valid(const std::uint8_t pubkey[32], const Manifest &manifest);

bool release_signature_valid(const Manifest &manifest);

}
