#pragma once

#include "remote/registry.hpp"

#include <cstdint>
#include <string>

namespace RemoteBridge::detail {

uint64_t now_ms();
bool start_threads();

void reply(uint32_t link, uint32_t id, bool ok, const std::string &body);

bool queue_push(uint32_t link, uint32_t id, RemoteFn fn, std::string args,
                uint64_t deadline_ms);
void queue_clear();

bool approval_request(uint32_t link, uint32_t id, const std::string &args,
                      uint64_t deadline_ms, std::string &error_code);
void approval_tick();
bool identity_op(const std::string &args, std::string &result,
                 std::string &error_code);

void apps_register();
void trophies_register();
void packages_register();
void look_register();
void look_remote_tick();

bool telemetry_op(const std::string &args, std::string &result,
                  std::string &error_code);

}
