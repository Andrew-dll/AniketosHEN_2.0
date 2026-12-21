#include "remote_internal.hpp"

#include "aniketos_shell/hardware/telemetry.hpp"
#include "onion_cjson.hpp"

namespace RemoteBridge::detail {

bool telemetry_op(const std::string &, std::string &result, std::string &) {
  AniketosShell::Telemetry::KeepRemoteLive();
  const AniketosShell::Telemetry::Snapshot s =
      AniketosShell::Telemetry::GetSnapshot();
  cJSON *out = cJSON_CreateObject();
  auto add_text = [out](const char *key, const std::string &value) {
    if (!value.empty())
      cJSON_AddStringToObject(out, key, value.c_str());
  };
  auto add_number = [out](bool valid, const char *key, double value) {
    if (valid)
      cJSON_AddNumberToObject(out, key, value);
  };
  add_text("model", s.model_valid ? s.model : "");
  add_text("firmware", s.firmware);
  add_text("kernel_build", s.kernel_build);
  add_text("soc", s.soc);
  add_number(s.cpu_threads > 0, "cpu_threads", s.cpu_threads);
  add_number(s.cpu_frequency_valid, "cpu_frequency_hz",
             static_cast<double>(s.cpu_frequency_hz));
  add_number(s.base_clock_hz > 0, "base_clock_hz",
             static_cast<double>(s.base_clock_hz));
  add_number(true, "swap_bytes", static_cast<double>(s.swap_bytes));
  cJSON_AddBoolToObject(out, "disc_drive", s.disc_drive);
  add_number(s.cpu_temperature_valid, "cpu_temperature_c", s.cpu_temperature_c);
  add_number(s.soc_temperature_valid, "soc_temperature_c", s.soc_temperature_c);
  add_number(s.fan_duty_valid, "fan_percent", s.fan_duty_percent);
  add_number(s.memory_valid, "memory_total_mb", s.memory_total_mb);
  add_number(s.memory_valid, "memory_used_mb", s.memory_used_mb);
  add_number(s.memory_valid, "memory_free_mb", s.memory_free_mb);
  add_number(s.storage_valid, "storage_total_bytes",
             static_cast<double>(s.storage_total_bytes));
  add_number(s.storage_valid, "storage_used_bytes",
             static_cast<double>(s.storage_used_bytes));
  add_number(s.storage_valid, "storage_free_bytes",
             static_cast<double>(s.storage_free_bytes));
  add_number(s.uptime_valid, "uptime_seconds",
             static_cast<double>(s.uptime_seconds));
  add_text("local_ip", s.local_ip_valid ? s.local_ip : "");
  add_number(s.shell_fps_valid, "shell_fps", s.shell_fps);
  add_number(true, "sampled_at_ms", static_cast<double>(s.sampled_at_ms));
  result = onion_cjson::print_owned(out);
  return true;
}

}
