/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. (The SST style mapping, style_of.) */
#include "aniketos_theme/custom_font.hpp"

#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <aniketos/proc_dmap.h>
#include <aniketos/settings.hpp>

#include <ps5/kernel.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AniketosTheme::CustomFont {
namespace {

namespace Diag = X5Guard::Diag;
using AniketosUI::MonotonicMs;
using AniketosUI::Reflect::DeclaredMethod;

struct ModuleSegment {
  uint64_t address;
  uint32_t size;
  int32_t prot;
};

struct ModuleInfo {
  uint64_t size;
  char name[256];
  ModuleSegment segments[4];
  uint32_t segment_count;
  uint8_t fingerprint[20];
};

static_assert(sizeof(ModuleInfo) == 0x160);

using OpenFunction = int (*)(const char *path, int flags, int mode);
using QueryFunction = int (*)(void *address, void **start, void **end,
                              uint32_t *prot);

OpenFunction s_open = nullptr;
QueryFunction s_query = nullptr;
uint64_t *s_slot = nullptr;
bool s_slot_writable = false;

struct Name {
  uint64_t *pointer = nullptr;
  uint64_t original = 0;
  char renamed[32] = {};
};

constexpr int kMaxNames = 16;
Name s_names[kMaxNames];
int s_name_count = 0;
int s_generation = 0;

struct StyleFiles {
  char style[4][256];
};

StyleFiles s_paths[2];
std::atomic<const StyleFiles *> s_swap{nullptr};

constexpr const char *kPending = ANIKETOS_DIST_USER_DATA_ROOT "/font_pending";
constexpr time_t kPendingSeconds = 30;
time_t s_pending_since = 0;
uint64_t s_relayout_at_ms = 0;
constexpr uint64_t kRelayoutDelayMs = 600;
constexpr int kReloadDelayMs = 1500;
bool s_held_back = false;

std::vector<std::string> s_files;
bool s_scanned = false;
std::string s_applied;
std::string s_checked_font_path;
bool s_checked_font_valid = false;

bool is_readable(const void *address, size_t length) {
  void *start = nullptr;
  void *end = nullptr;
  uint32_t prot = 0;
  return s_query &&
         s_query(const_cast<void *>(address), &start, &end, &prot) == 0 &&
         (prot & PROT_READ) != 0 &&
         static_cast<const char *>(address) + length <=
             static_cast<const char *>(end);
}

bool is_latin_font_name(const char *name, size_t length) {
  return length > 8 && length < sizeof(Name::renamed) &&
         std::strncmp(name, "SST-", 4) == 0 &&
         std::strncmp(name + length - 4, ".otf", 4) == 0;
}

bool is_renamed_font(const char *path) {
  const char *name = std::strrchr(path, '/');
  name = name ? name + 1 : path;
  const size_t length = std::strlen(name);
  return length > 8 && std::strncmp(name, "SST-", 4) == 0 &&
         name[length - 4] == '.' && name[length - 3] == 'k' &&
         std::isalnum(static_cast<unsigned char>(name[length - 2])) &&
         std::isalnum(static_cast<unsigned char>(name[length - 1]));
}

int font_style_index(const char *path) {
  const char *name = std::strrchr(path, '/');
  name = name ? name + 1 : path;
  const char *dot = std::strchr(name, '.');
  const size_t length =
      dot ? static_cast<size_t>(dot - name) : std::strlen(name);
  const auto matches = [&](const char *variant) {
    return std::strlen(variant) == length &&
           std::strncmp(name, variant, length) == 0;
  };
  if (matches("SST-BoldItalic"))
    return 3;
  if (matches("SST-Bold"))
    return 1;
  for (size_t i = 0; i + 6 <= length; ++i)
    if (std::strncmp(name + i, "Italic", 6) == 0)
      return 2;
  return 0;
}

int open_hook(const char *path, int flags, int mode) {
  if (!path || !is_renamed_font(path))
    return s_open(path, flags, mode);
  const StyleFiles *files = s_swap.load(std::memory_order_acquire);
  const char *file = files ? files->style[font_style_index(path)] : nullptr;
  if (file && *file) {
    const int fd = s_open(file, flags, mode);
    if (fd >= 0)
      return fd;
  }
  std::string stock_path(path);
  stock_path.replace(stock_path.size() - 3, 3, "otf");
  return s_open(stock_path.c_str(), flags, mode);
}

void collect_font_names(const ModuleSegment &segment) {
  const size_t word_count = segment.size / sizeof(uint64_t);
  if (word_count < 3)
    return;
  auto *words = reinterpret_cast<uint64_t *>(segment.address);
  auto *last = words + word_count - 3;
  for (; words <= last && s_name_count < kMaxNames; ++words) {
    const uint64_t length = words[1];
    if (!words[0] || words[2] != 0 || length < 9 ||
        length >= sizeof(Name::renamed))
      continue;
    const char *text = reinterpret_cast<const char *>(words[0]);
    if (!is_readable(text, length + 1) || text[length] != '\0' ||
        !is_latin_font_name(text, length))
      continue;
    Name &name = s_names[s_name_count++];
    name.pointer = words;
    name.original = words[0];
    std::memcpy(name.renamed, text, length);
  }
}

bool patch_import(std::string &why) {
  using GetModuleInfoFn = int (*)(uint32_t handle, ModuleInfo *info);
  uint32_t kernel = 0;
  uint32_t psm = 0;
  const bool kernel_found =
      kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &kernel) == 0 ||
      kernel_dynlib_handle(getpid(), "libkernel.sprx", &kernel) == 0;
  if (!Diag::Note(Diag::Kind::Symbol, "libkernel_sys|libkernel:handle",
                  kernel_found, "neither module handle found")) {
    why = "libkernel handle not found";
    return false;
  }
  if (!Diag::Note(Diag::Kind::Symbol, "libScePsm.sprx:handle",
                  kernel_dynlib_handle(getpid(), "libScePsm.sprx", &psm) == 0 &&
                      psm,
                  "libScePsm.sprx not loaded in ShellUI")) {
    why = "libScePsm.sprx not loaded";
    return false;
  }
  s_open = reinterpret_cast<OpenFunction>(
      kernel_dynlib_dlsym(getpid(), kernel, "sceKernelOpen"));
  s_query = reinterpret_cast<QueryFunction>(
      kernel_dynlib_dlsym(getpid(), kernel, "sceKernelQueryMemoryProtection"));
  const auto get_module_info = reinterpret_cast<GetModuleInfoFn>(
      kernel_dynlib_dlsym(getpid(), kernel, "sceKernelGetModuleInfo"));
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelOpen", s_open != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelQueryMemoryProtection",
             s_query != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelGetModuleInfo",
             get_module_info != nullptr);
  ModuleInfo info{};
  info.size = sizeof(info);
  const int info_result =
      get_module_info ? get_module_info(psm, &info) : -1;
  if (!s_open || !s_query || !get_module_info || info_result != 0 ||
      info.segment_count == 0 || info.segment_count > 4) {
    if (get_module_info)
      Diag::Note(Diag::Kind::Other, "libScePsm:module info", false,
                 "sceKernelGetModuleInfo=" + std::to_string(info_result) +
                     ", segments=" + std::to_string(info.segment_count));
    why = "libkernel symbols or libScePsm module info missing";
    return false;
  }
  const uint64_t wanted = reinterpret_cast<uint64_t>(s_open);
  std::string evidence;
  for (uint32_t i = 0; i < info.segment_count; ++i) {
    const ModuleSegment &segment = info.segments[i];
    char line[96];
    std::snprintf(line, sizeof(line), "seg%u size=0x%x prot=%d", i,
                  segment.size, segment.prot);
    evidence += (evidence.empty() ? "" : "; ") + std::string(line);
    if ((segment.prot & PROT_EXEC) || !(segment.prot & PROT_READ)) {
      evidence += " skipped";
      continue;
    }
    const int names_before = s_name_count;
    if (segment.prot & PROT_WRITE)
      collect_font_names(segment);
    evidence += " names=" + std::to_string(s_name_count - names_before);
    if (s_slot)
      continue;
    auto *words = reinterpret_cast<uint64_t *>(segment.address);
    for (uint32_t word_index = 0; word_index < segment.size / 8;
         ++word_index) {
      if (words[word_index] != wanted)
        continue;
      bool writable = (segment.prot & PROT_WRITE) != 0;
      if (!writable) {
        Diag::Probe probe;
        writable = kernel_mprotect(getpid(), segment.address, segment.size,
                                   PROT_READ | PROT_WRITE) == 0;
        Diag::Note(Diag::Kind::Other, "libScePsm:import segment writable",
                   writable,
                   "kernel_mprotect RW failed on seg" + std::to_string(i));
      }
      std::snprintf(line, sizeof(line), " slot at +0x%x", word_index * 8);
      evidence += line;
      s_slot = &words[word_index];
      s_slot_writable = writable;
      break;
    }
  }
  Diag::Note(Diag::Kind::Pattern, "libScePsm:sceKernelOpen import slot",
             s_slot != nullptr, evidence);
  Diag::Note(Diag::Kind::Pattern, "libScePsm:SST-*.otf name table",
             s_name_count > 0, evidence);
  if (!s_slot || s_name_count == 0) {
    s_slot = nullptr;
    why = !s_name_count ? "no SST-*.otf font name table in libScePsm data"
                        : "sceKernelOpen import slot not in libScePsm data";
    return false;
  }
  const uint64_t hook = reinterpret_cast<uint64_t>(&open_hook);
  bool wrote = false;
  if (s_slot_writable) {
    __atomic_store_n(s_slot, hook, __ATOMIC_RELEASE);
    wrote = true;
  } else {
    wrote = aniketos_proc_copyin(getpid(), reinterpret_cast<uint64_t>(s_slot),
                                 &hook, sizeof(hook)) == 0;
  }
  if (!Diag::Note(Diag::Kind::Other, "libScePsm:sceKernelOpen import write",
                  wrote, "both mprotect and DMAP write failed")) {
    s_slot = nullptr;
    why = "libScePsm sceKernelOpen import slot could not be written";
    return false;
  }
  return true;
}

void set_font_names(bool enabled) {
  constexpr char kDigits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  const int generation = s_generation % (36 * 36);
  for (int i = 0; i < s_name_count; ++i) {
    Name &name = s_names[i];
    if (enabled) {
      const size_t length = std::strlen(name.renamed);
      name.renamed[length - 3] = 'k';
      name.renamed[length - 2] = kDigits[generation / 36];
      name.renamed[length - 1] = kDigits[generation % 36];
    }
    __atomic_store_n(name.pointer,
                     enabled ? reinterpret_cast<uint64_t>(name.renamed)
                             : name.original,
                     __ATOMIC_RELEASE);
  }
}

bool is_valid_font_file(const std::string &path) {
  const size_t dot = path.rfind('.');
  if (dot == std::string::npos)
    return false;
  std::string extension = path.substr(dot);
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::tolower(ch));
                 });
  if (extension != ".ttf" && extension != ".otf")
    return false;
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  struct stat info {};
  unsigned char header[4] = {};
  constexpr unsigned char kTrueTypeHeader[] = {0x00, 0x01, 0x00, 0x00};
  const bool valid =
      fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
      read(fd, header, sizeof(header)) ==
          static_cast<ssize_t>(sizeof(header)) &&
      (std::memcmp(header, kTrueTypeHeader, sizeof(header)) == 0 ||
       std::memcmp(header, "OTTO", sizeof(header)) == 0 ||
       std::memcmp(header, "true", sizeof(header)) == 0);
  close(fd);
  return valid;
}

bool is_checked_font_file(const std::string &path) {
  if (path != s_checked_font_path) {
    s_checked_font_path = path;
    s_checked_font_valid = is_valid_font_file(path);
  }
  return s_checked_font_valid;
}

const std::string &wanted_font_path() {
  static const std::string kSystemFont;
  if (s_held_back || !g_settings.custom_font_enabled)
    return kSystemFont;
  const std::vector<std::string> &files = Files();
  const bool configured_available =
      std::find(files.begin(), files.end(), g_settings.custom_font_path) !=
      files.end();
  const std::string &chosen =
      configured_available ? g_settings.custom_font_path
      : files.empty() ? kSystemFont
                      : files.front();
  return chosen.empty() || is_checked_font_file(chosen) ? chosen
                                                        : kSystemFont;
}

bool invoke_static(const char *name_space, const char *klass,
                   const char *method, int count, void **args) {
  MonoClass *type =
      pui_img && mono_class_from_name
          ? mono_class_from_name(pui_img, name_space, klass)
          : nullptr;
  MonoMethod *found =
      type && mono_class_get_method_from_name
          ? DeclaredMethod(type, method, count)
          : nullptr;
  const bool invoked = found && mono_runtime_invoke;
  MonoObject *exception = nullptr;
  if (invoked)
    mono_runtime_invoke(found, nullptr, args, &exception);
  const bool ok = invoked && !exception;
  Diag::Note(Diag::Kind::Method, (std::string(klass) + "." + method).c_str(),
             ok,
             !type ? "class not found"
             : !found ? "no such method"
             : !invoked ? "mono_runtime_invoke unresolved"
                        : "threw",
             "CustomFont");
  return ok;
}

void relayout_labels() {
  if (!pui_img || !mono_class_from_name || !mono_runtime_invoke ||
      !mono_object_get_class || !mono_class_get_method_from_name)
    return;
  MonoClass *system =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI", "UISystem");
  MonoMethod *get_layout = DeclaredMethod(system, "get_LayoutSettings", 0);
  MonoObject *exception = nullptr;
  MonoObject *layout =
      get_layout ? mono_runtime_invoke(get_layout, nullptr, nullptr, &exception)
                 : nullptr;
  MonoClass *layout_class = layout ? mono_object_get_class(layout) : nullptr;
  MonoMethod *get_locale =
      DeclaredMethod(layout_class, "get_ForceOverriddenLocale", 0);
  MonoMethod *set_locale =
      DeclaredMethod(layout_class, "set_ForceOverriddenLocale", 1);
  if (!get_locale || !set_locale || exception) {
    Diag::Note(Diag::Kind::Method,
               "UISystem.LayoutSettings.ForceOverriddenLocale", false,
               !get_layout ? "UISystem.get_LayoutSettings not found"
               : exception ? "get_LayoutSettings threw"
                           : "get/set_ForceOverriddenLocale not found",
               "CustomFont");
    return;
  }
  MonoObject *locale =
      mono_runtime_invoke(get_locale, layout, nullptr, &exception);
  const char *text =
      locale && mono_string_to_utf8
          ? mono_string_to_utf8(reinterpret_cast<MonoString *>(locale))
          : nullptr;
  const bool ours = !locale || (text && text[0] == '\0');
  if (text && mono_free)
    mono_free(const_cast<char *>(text));
  if (!ours || exception)
    return;
  void *args[1] = {nullptr};
  if (!locale) {
    MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
    MonoString *empty =
        domain && mono_string_new ? mono_string_new(domain, "") : nullptr;
    if (!empty)
      return;
    args[0] = empty;
  }
  mono_runtime_invoke(set_locale, layout, args, &exception);
}

void refresh_text() {
  if (!invoke_static("Sce.PlayStation.PUI.UI3", "UIFont", "ClearCache", 0,
                     nullptr))
    return;
  MonoClass *manager =
      pui_img && mono_class_from_name
          ? mono_class_from_name(pui_img, "Sce.PlayStation.PUI",
                                 "UIFontManager")
          : nullptr;
  MonoClassField *cache_field =
      manager && mono_class_get_field_from_name
          ? mono_class_get_field_from_name(manager, "lruCache")
          : nullptr;
  if (manager && !cache_field) {
    invoke_static("Sce.PlayStation.PUI", "UIFontManager", "ClearCache", 0,
                  nullptr);
    relayout_labels();
    return;
  }
  MonoObject *cache = nullptr;
  if (cache_field && mono_class_vtable && mono_field_static_get_value &&
      mono_domain_get) {
    if (MonoVTable *vtable = mono_class_vtable(mono_domain_get(), manager))
      mono_field_static_get_value(vtable, cache_field, &cache);
  }
  MonoClassField *count = nullptr;
  if (cache && mono_object_get_class && mono_class_get_field_from_name) {
    if (MonoClass *cache_class = mono_object_get_class(cache))
      count = mono_class_get_field_from_name(cache_class, "_count");
  }
  int zero = 0;
  if (count && mono_field_set_value)
    mono_field_set_value(cache, count, &zero);
  Diag::Note(Diag::Kind::Field, "UIFontManager.lruCache._count",
             count != nullptr,
             !manager ? "UIFontManager class not found"
             : !cache_field ? "lruCache field not found"
             : !cache ? "lruCache is null"
                      : "_count field not found",
             "CustomFont");
  relayout_labels();
}

}

const std::vector<std::string> &Files(bool rescan) {
  if (s_scanned && !rescan)
    return s_files;
  s_scanned = true;
  s_checked_font_path.clear();
  s_checked_font_valid = false;
  s_files.clear();
  (void)mkdir(kDirectory, 0777);
  DIR *directory = opendir(kDirectory);
  Diag::Note(Diag::Kind::File, kDirectory, directory != nullptr,
             "opendir errno " + std::to_string(errno), "CustomFont");
  if (directory) {
    while (const dirent *entry = readdir(directory)) {
      const std::string name = entry->d_name;
      std::string extension =
          name.size() > 4 ? name.substr(name.size() - 4) : std::string();
      std::transform(extension.begin(), extension.end(), extension.begin(),
                     [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                     });
      if (!name.empty() && name[0] != '.' &&
          (extension == ".otf" || extension == ".ttf"))
        s_files.push_back(std::string(kDirectory) + "/" + name);
    }
    closedir(directory);
  }
  std::sort(s_files.begin(), s_files.end());
  return s_files;
}

int Generation() { return s_generation; }

void Install() {
  Diag::Scope scope("CustomFont");
  if (unlink(kPending) == 0) {
    s_held_back = true;
    Diag::FeatureOff(
        "CustomFont",
        "ShellUI went down with a custom font: system font kept until the "
        "switch is turned off and on");
  }
  std::string why;
  if (!s_slot && !patch_import(why))
    Diag::FeatureOff("CustomFont", why);
}

void Tick() {
  if (!s_slot)
    return;
  if (s_relayout_at_ms && MonotonicMs() >= s_relayout_at_ms) {
    s_relayout_at_ms = 0;
    relayout_labels();
  }
  if (s_pending_since &&
      std::time(nullptr) - s_pending_since > kPendingSeconds) {
    unlink(kPending);
    s_pending_since = 0;
  }
  if (s_held_back && !g_settings.custom_font_enabled)
    s_held_back = false;
  const std::string &wanted = wanted_font_path();
  if (wanted == s_applied)
    return;
  s_applied = wanted;
  if (!wanted.empty()) {
    const int fd = open(kPending, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0)
      close(fd);
    s_pending_since = std::time(nullptr);
  }
  const StyleFiles *current = s_swap.load(std::memory_order_relaxed);
  StyleFiles *next = current == &s_paths[0] ? &s_paths[1] : &s_paths[0];
  for (auto &style : next->style)
    std::snprintf(style, sizeof(style), "%s", wanted.c_str());
  s_swap.store(wanted.empty() ? nullptr : next, std::memory_order_release);
  ++s_generation;
  set_font_names(!wanted.empty());
  refresh_text();
  s_relayout_at_ms = MonotonicMs() + kRelayoutDelayMs;
  shellui_request_home_reload_after(kReloadDelayMs);
  shellui_request_presence_reload(kReloadDelayMs, false);
}

}
