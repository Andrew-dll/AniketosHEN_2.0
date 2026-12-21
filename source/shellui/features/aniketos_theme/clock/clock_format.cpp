#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_theme/clock/clock_text.hpp"
#include "clock_internal.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/settings.hpp>

#include <algorithm>
#include <cstdio>

namespace ShellClock {
namespace {

int s_language_setting = -1;
bool s_language_ready = false;

std::string two_digits(int value) {
  char buffer[8];
  std::snprintf(buffer, sizeof(buffer), "%02d", value);
  return buffer;
}

int system_date_order() {
  switch (toolbox_i18n::active_lang()) {
  case toolbox_i18n::Lang::En:
    return 2;
  case toolbox_i18n::Lang::ZhHans:
  case toolbox_i18n::Lang::ZhHant:
  case toolbox_i18n::Lang::Ja:
  case toolbox_i18n::Lang::Ko:
    return 3;
  default:
    return 1;
  }
}

int effective_date_order() {
  if (g_settings.shell_clock_date_order != 0)
    return g_settings.shell_clock_date_order;
  return system_date_order();
}

bool system_twelve_hour(bool *leading_zero) {
  ClockText::Time parsed;
  if (!ClockText::Parse(s_native.stock_time.c_str(), &parsed,
                        ClockText::Separators::ColonOrDot))
    return false;
  if (leading_zero)
    *leading_zero = parsed.hour_digits == 2 && parsed.hour < 10;
  return parsed.twelve_hour;
}

const char *date_separator() {
  switch (g_settings.shell_clock_date_separator) {
  case 1:
    return "/";
  case 2:
    return ".";
  case 3:
    return "-";
  case 4:
    return " ";
  case 5:
    return " · ";
  default:
    if (g_settings.shell_clock_month_style != 0)
      return " ";
    return effective_date_order() == 2 ? "/" : ".";
  }
}

std::string translated_indexed(const char *group, int index,
                               const char *style) {
  char key[64];
  std::snprintf(key, sizeof(key), "clock.%s.%s.list", group, style);
  const std::string list = toolbox_i18n::tr(key);
  size_t begin = 0;
  for (int current = 0; current < index; ++current) {
    const size_t separator = list.find('|', begin);
    if (separator == std::string::npos)
      return {};
    begin = separator + 1;
  }
  const size_t end = list.find('|', begin);
  if (end == std::string::npos)
    return list.substr(begin);
  return list.substr(begin, end - begin);
}

std::string json_color(int r, int g, int b) {
  char text[16];
  std::snprintf(text, sizeof(text), "\"#%02x%02x%02x\"", std::clamp(r, 0, 255),
                std::clamp(g, 0, 255), std::clamp(b, 0, 255));
  return text;
}

std::string json_animation() {
  if (s_game_focused)
    return "null";
  timespec wall{}, mono{};
  clock_gettime(CLOCK_REALTIME, &wall);
  clock_gettime(CLOCK_MONOTONIC, &mono);
  int64_t origin_offset_ms =
      (static_cast<int64_t>(wall.tv_sec - mono.tv_sec) * 1000000000 +
       (wall.tv_nsec - mono.tv_nsec)) /
      1000000;
  char text[160];
  if (AniketosTheme::GlobalTheme::LookAnimated()) {
    std::snprintf(
        text, sizeof(text),
        "{\"m\":%d,\"sp\":%.2f,\"r\":%.4f,\"g\":%.4f,\"b\":%.4f,"
        "\"o\":%lld}",
        std::clamp(g_settings.vsh_color_animation, 0, 3),
        std::clamp(g_settings.vsh_color_animation_speed, 25, 400) / 100.0,
        std::clamp(g_settings.vsh_left_r, 0.0f, 1.0f),
        std::clamp(g_settings.vsh_left_g, 0.0f, 1.0f),
        std::clamp(g_settings.vsh_left_b, 0.0f, 1.0f),
        static_cast<long long>(origin_offset_ms));
    return text;
  }
  if (AniketosTheme::GlobalTheme::OwnsLook() || !clock_animation_active())
    return "null";
  const AniketosTheme::ThemeConfig config = clock_animation_config();
  const AniketosTheme::HSV glow = AniketosTheme::RGBToHSV(config.glow);
  const uint64_t started = s_animation_started_ms;
  if (started)
    origin_offset_ms += static_cast<int64_t>(started);
  else
    origin_offset_ms += static_cast<int64_t>(MonotonicMs());
  std::snprintf(
      text, sizeof(text),
      "{\"m\":0,\"sp\":%.2f,\"h\":%.4f,\"s\":%.4f,\"v\":%.4f,"
      "\"o\":%lld}",
      std::clamp(config.animation_speed, 0.25f, 4.0f), glow.h,
      std::max(glow.s, 0.88f), std::max(glow.v, 0.70f),
      static_cast<long long>(origin_offset_ms));
  return text;
}

std::string json_names(const char *group, int count, int style) {
  if (style == 0)
    return "null";
  const char *style_name = style == 1 ? "short" : "long";
  std::string out = "[";
  for (int index = 0; index < count; ++index) {
    const std::string name = translated_indexed(group, index, style_name);
    if (name.empty())
      return "null";
    if (index)
      out += ',';
    out += JsString(name);
  }
  out += ']';
  return out;
}

const char *json_bool(bool value) { return value ? "true" : "false"; }

std::string preview_text(std::string (*format)(const std::tm &)) {
  const time_t now = std::time(nullptr);
  sync_clock_language(now);
  std::tm local{};
  return local_time(now, local) ? format(local) : std::string();
}

}

void sync_clock_language(time_t) {
  if (s_language_ready && s_language_setting == g_settings.ui_lang)
    return;
  s_language_setting = g_settings.ui_lang;
  toolbox_i18n::apply_system_or_ui_lang(s_language_setting);
  s_language_ready = true;
  s_force_refresh = true;
}

uint64_t settings_signature() {
  uint64_t signature = custom_clock_drawn_here() ? 1u : 0u;
  for (const int setting :
       {g_settings.shell_clock_show_seconds ? 1 : 0,
        g_settings.shell_clock_show_date ? 1 : 0,
        g_settings.shell_clock_show_year ? 1 : 0,
        g_settings.shell_clock_hour_format,
        g_settings.shell_clock_date_order,
        g_settings.shell_clock_month_style,
        g_settings.shell_clock_weekday_style,
        g_settings.shell_clock_date_separator,
        g_settings.shell_clock_time_font_size,
        g_settings.shell_clock_date_font_size,
        std::clamp(g_settings.shell_clock_date_spacing, -80, 160) + 80,
        g_settings.shell_clock_time_r,
        g_settings.shell_clock_time_g,
        g_settings.shell_clock_time_b,
        g_settings.shell_clock_date_r,
        g_settings.shell_clock_date_g,
        g_settings.shell_clock_date_b,
        toolbox_i18n::active_ui_lang_value()})
    signature = signature * 31u + static_cast<unsigned>(setting);
  return signature;
}

std::string format_time(const std::tm &local) {
  const int mode = std::clamp(g_settings.shell_clock_hour_format, 0, 2);
  bool twelve_hour = mode == 2;
  bool leading_zero = mode == 1;
  if (mode == 0)
    twelve_hour = system_twelve_hour(&leading_zero);
  int hour = local.tm_hour;
  if (twelve_hour) {
    hour %= 12;
    if (hour == 0)
      hour = 12;
  }
  const int hour_width = leading_zero ? 2 : 1;
  char buffer[48];
  if (g_settings.shell_clock_show_seconds)
    std::snprintf(buffer, sizeof(buffer), "%0*d:%02d:%02d", hour_width, hour,
                  local.tm_min, local.tm_sec);
  else
    std::snprintf(buffer, sizeof(buffer), "%0*d:%02d", hour_width, hour,
                  local.tm_min);
  std::string result(buffer);
  if (twelve_hour) {
    result += ' ';
    result += toolbox_i18n::tr(local.tm_hour < 12 ? "clock.am" : "clock.pm");
  }
  return result;
}

std::string format_date(const std::tm &local) {
  const int month_style = std::clamp(g_settings.shell_clock_month_style, 0, 2);
  const int weekday_style =
      std::clamp(g_settings.shell_clock_weekday_style, 0, 2);
  const std::string day = two_digits(local.tm_mday);
  const std::string numeric_month = two_digits(local.tm_mon + 1);
  std::string month =
      month_style == 0
          ? numeric_month
          : translated_indexed("month", local.tm_mon,
                               month_style == 1 ? "short" : "long");
  if (month.empty())
    month = numeric_month;
  const std::string year = g_settings.shell_clock_show_year
                               ? std::to_string(local.tm_year + 1900)
                               : std::string();
  const char *separator = date_separator();
  const int order = effective_date_order();
  std::string result;
  auto append = [&](const std::string &component) {
    if (component.empty())
      return;
    if (!result.empty())
      result += separator;
    result += component;
  };
  if (order == 2) {
    append(month);
    append(day);
    append(year);
  } else if (order == 3) {
    append(year);
    append(month);
    append(day);
  } else {
    append(day);
    append(month);
    append(year);
  }
  if (weekday_style != 0) {
    const std::string weekday = translated_indexed(
        "weekday", local.tm_wday,
        weekday_style == 1 ? "short" : "long");
    if (!weekday.empty())
      result = weekday + ", " + result;
  }
  return result;
}

std::string PreviewTime() { return preview_text(format_time); }

std::string PreviewDate() { return preview_text(format_date); }

std::string ScriptConfig() {
  std::string out =
      std::string("{\"on\":") + json_bool(custom_clock_on());
  out += ",\"hot\":";
  out += json_bool(AniketosShell::ShellMenu::IsVisible());
  out += ",\"seconds\":";
  out += json_bool(g_settings.shell_clock_show_seconds);
  out += ",\"hour\":" +
         std::to_string(std::clamp(g_settings.shell_clock_hour_format, 0, 2));
  out += ",\"am\":" + JsString(toolbox_i18n::tr("clock.am"));
  out += ",\"pm\":" + JsString(toolbox_i18n::tr("clock.pm"));
  out += ",\"date\":";
  out += json_bool(g_settings.shell_clock_show_date);
  out += ",\"order\":" + std::to_string(effective_date_order());
  out += ",\"sep\":" + JsString(date_separator());
  out += ",\"year\":";
  out += json_bool(g_settings.shell_clock_show_year);
  out += ",\"months\":" +
         json_names("month", 12,
                    std::clamp(g_settings.shell_clock_month_style, 0, 2));
  out += ",\"weekdays\":" +
         json_names("weekday", 7,
                    std::clamp(g_settings.shell_clock_weekday_style, 0, 2));
  out += ",\"tc\":" +
         json_color(g_settings.shell_clock_time_r, g_settings.shell_clock_time_g,
                    g_settings.shell_clock_time_b);
  static const int default_time_size =
      aniketos::Settings{}.shell_clock_time_font_size;
  const int time_font_size =
      g_settings.shell_clock_time_font_size == default_time_size
          ? 0
          : std::clamp(g_settings.shell_clock_time_font_size, 8, 96);
  out += ",\"ts\":" + std::to_string(time_font_size);
  out += ",\"anim\":" + json_animation();
  out += ",\"dc\":" +
         json_color(g_settings.shell_clock_date_r, g_settings.shell_clock_date_g,
                    g_settings.shell_clock_date_b);
  out += ",\"ds\":" +
         std::to_string(std::clamp(g_settings.shell_clock_date_font_size, 8, 96));
  const int gap =
      std::max(0, 6 + std::clamp(g_settings.shell_clock_date_spacing, -80, 160));
  out += ",\"gap\":" + std::to_string(gap);
  return out + "}";
}

}
