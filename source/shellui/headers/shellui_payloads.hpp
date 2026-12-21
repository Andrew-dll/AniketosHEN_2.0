#pragma once

#include "shellui_types.hpp"

#include <vector>

std::vector<PayloadEntry> shellui_scan_payloads();

void shellui_payload_start(const PayloadEntry &entry);

bool shellui_payload_stop(const PayloadEntry &entry);
