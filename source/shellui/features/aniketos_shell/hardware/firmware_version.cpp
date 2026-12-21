#include "aniketos_shell/hardware/firmware_version.hpp"

#include "x5guard/diag.hpp"

#include <ps5/kernel.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace AniketosShell::Firmware {
namespace {

bool is_decimal_byte(unsigned byte) {
  return (byte >> 4) <= 9 && (byte & 0xfu) <= 9;
}

bool is_valid_version(uint32_t version) {
  const unsigned major = (version >> 24) & 0xffu;
  const unsigned minor = (version >> 16) & 0xffu;
  return major > 0 && is_decimal_byte(major) && is_decimal_byte(minor);
}

bool is_valid_text(const char *text, size_t capacity) {
  if (!text || capacity == 0 || text[0] == '\0')
    return false;
  for (size_t i = 0; i < capacity; ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    if (c == '\0')
      return true;
    if (c < 0x20 || c > 0x7e)
      return false;
  }
  return false;
}

void format_version(uint32_t version, char *out, size_t capacity) {
  const unsigned major = (version >> 24) & 0xffu;
  const unsigned minor = (version >> 16) & 0xffu;
  std::snprintf(out, capacity, "%x.%02x", major, minor);
}

}

bool Read(OrbisKernelSwVersion &out) {
  out = {};

  const uint32_t kernel_version = kernel_get_fw_version();

  OrbisKernelSwVersion exported{};
  const bool export_read =
      sceKernelGetProsperoSystemSwVersion != nullptr &&
      sceKernelGetProsperoSystemSwVersion(&exported) == 0 &&
      is_valid_version(exported.version);

  const bool kernel_read = is_valid_version(kernel_version);
  static std::once_flag noted;
  std::call_once(noted, [&] {
    namespace Diag = X5Guard::Diag;
    char evidence[64];
    const char *export_state = !sceKernelGetProsperoSystemSwVersion
                                   ? "unresolved"
                                   : export_read ? "valid" : "invalid";
    std::snprintf(evidence, sizeof(evidence), "kernel 0x%08x, export %s",
                  kernel_version, export_state);
    Diag::Note(Diag::Kind::Other, "kernel_get_fw_version", kernel_read,
               evidence, "FirmwareVersion");
    Diag::Note(Diag::Kind::Symbol,
               "libkernel:sceKernelGetProsperoSystemSwVersion", export_read,
               evidence, "FirmwareVersion");
    if (!kernel_read && !export_read)
      Diag::FeatureOff(
          "FirmwareVersion",
          std::string("no valid version number: ") + evidence);
  });
  if (!kernel_read && !export_read)
    return false;

  out.version = kernel_read ? kernel_version : exported.version;
  if (export_read && exported.version == out.version &&
      is_valid_text(exported.version_str, sizeof(exported.version_str))) {
    const size_t length = std::strlen(exported.version_str);
    std::memcpy(out.version_str, exported.version_str, length + 1);
  } else {
    format_version(out.version, out.version_str, sizeof(out.version_str));
  }
  return true;
}

std::string Short(const OrbisKernelSwVersion &firmware) {
  char text[16]{};
  if (is_valid_version(firmware.version)) {
    format_version(firmware.version, text, sizeof(text));
    return text;
  }
  const char *full = firmware.version_str;
  if (!is_valid_text(full, sizeof(firmware.version_str)))
    return {};
  const char *dot = std::strchr(full, '.');
  if (!dot || dot == full)
    return full;
  const size_t prefix_length = static_cast<size_t>(dot - full) + 1;
  std::string out(full, prefix_length);
  for (const char *c = dot + 1;
       *c >= '0' && *c <= '9' && out.size() < prefix_length + 2; ++c)
    out += *c;
  return out;
}

}
