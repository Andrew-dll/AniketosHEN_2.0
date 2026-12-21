/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include "monodef.h"

#include <atomic>
#include <string>

namespace remote_play {

enum class PairingState : unsigned char {
  Idle,
  Waiting,
  Paired,
  Failed,
  Cancelled,
};

inline bool try_finish_pairing(std::atomic<PairingState> &state,
                               PairingState terminal_state) {
  PairingState expected = PairingState::Waiting;
  return state.compare_exchange_strong(expected, terminal_state,
                                       std::memory_order_acq_rel);
}

}

extern std::string g_remote_play_info;

void generate_remote_play_xml(std::string &xml_buffer);

void remote_play_bind_page(MonoObject *page);

bool remote_play_handle_popping(MonoObject *outgoing);
