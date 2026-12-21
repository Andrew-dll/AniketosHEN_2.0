#include "aniketos_theme/toggle_styles.hpp"
#include "aniketos_theme/toggle_style_table.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/mono_text.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/ui_color.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include "onion_cjson.hpp"

#include <cstdio>
#include <utility>
#include <vector>

namespace AniketosTheme::ToggleStyles {
namespace {

using AniketosUI::UIColor;
namespace Reflect = AniketosUI::Reflect;

int wanted_style() {
  return CustomizationOn() ? g_settings.shell_toggle_style : 0;
}

const Style *chosen() { return StyleAt(wanted_style()); }

constexpr const char *kPieceName = "id_aniketos_toggle_piece";

struct Tracked {
  uint32_t owner = 0;
  uint32_t frame = 0;
  uint32_t fill = 0;
  std::vector<uint32_t> pieces;
  int style = 0;
  bool on = false;
  uint64_t changed_ms = 0;
  UIColor frame_color{}, fill_color{};
  float frame_border = 0.0f;
  float fill_border = 0.0f;
  bool frame_clip = false;
};

MonoClass *s_panel_class = nullptr;
std::vector<Tracked> s_tracked;
int s_own_calls = 0;
int32_t s_color_space = 0;
NativeSwitchColors s_native;

MonoObject *call(MonoObject *object, const char *name, void **args = nullptr,
                 int argc = 0) {
  MonoMethod *found = Reflect::MethodOf(object, name, argc);
  if (!found)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *result = mono_runtime_invoke(found, object, args, &exception);
  return exception ? nullptr : result;
}

template <typename Value>
void set_property(MonoObject *object, const char *setter, Value value) {
  void *args[1] = {&value};
  call(object, setter, args, 1);
}

bool boolean(MonoObject *object, const char *getter, bool fallback) {
  MonoObject *boxed = call(object, getter);
  return boxed ? *static_cast<bool *>(mono_object_unbox(boxed)) : fallback;
}

int integer(MonoObject *object, const char *getter, int fallback) {
  MonoObject *boxed = call(object, getter);
  return boxed ? *static_cast<int *>(mono_object_unbox(boxed)) : fallback;
}

void remove_pieces(Tracked &entry) {
  for (uint32_t &handle : entry.pieces) {
    MonoObject *panel = Reflect::Target(handle);
    if (panel)
      call(panel, "RemoveFromParent", nullptr, 0);
    Reflect::Release(handle);
  }
  entry.pieces.clear();
}

void restore(Tracked &entry) {
  remove_pieces(entry);
  if (MonoObject *frame = Reflect::Target(entry.frame)) {
    set_property(frame, "set_ClipChildren", entry.frame_clip);
    set_property(frame, "set_BorderWidth", entry.frame_border);
    set_property(frame, "set_BackgroundColor", entry.frame_color);
  }
  if (MonoObject *fill = Reflect::Target(entry.fill)) {
    set_property(fill, "set_BorderWidth", entry.fill_border);
    set_property(fill, "set_BackgroundColor", entry.fill_color);
  }
}

void forget(Tracked &entry) {
  for (uint32_t &handle : entry.pieces)
    Reflect::Release(handle);
  Reflect::Release(entry.frame);
  Reflect::Release(entry.fill);
  Reflect::Release(entry.owner);
}

Tracked *tracked_switch(MonoObject *owner) {
  for (Tracked &entry : s_tracked)
    if (Reflect::Target(entry.owner) == owner)
      return &entry;
  for (size_t i = 0; i < s_tracked.size();) {
    if (Reflect::Target(s_tracked[i].owner)) {
      ++i;
      continue;
    }
    forget(s_tracked[i]);
    s_tracked.erase(
        s_tracked.begin() +
        static_cast<std::vector<Tracked>::difference_type>(i));
  }
  if (s_tracked.size() >= 96)
    return nullptr;
  Tracked fresh;
  Reflect::Hold(fresh.owner, owner);
  s_tracked.push_back(std::move(fresh));
  return &s_tracked.back();
}

MonoObject *switch_of(MonoObject *panel) {
  MonoObject *parent = call(panel, "get_Parent");
  if (!parent)
    return nullptr;
  return integer(parent, "get_Style", -1) == 4 ? parent : nullptr;
}

void place(MonoObject *panel, const Style &style, const Piece &part, bool on,
           float elapsed, bool settled) {
  const Shape shape = ShapeOf(style, part, on, elapsed, settled);
  const auto color = [](const float c[4]) {
    return UIColor{c[0], c[1], c[2], c[3], s_color_space};
  };
  set_property(panel, "set_X", shape.x);
  set_property(panel, "set_Y", shape.y);
  set_property(panel, "set_Width", shape.w);
  set_property(panel, "set_Height", shape.h);
  set_property(panel, "set_BorderRadius", shape.radius);
  set_property(panel, "set_BackgroundColor", color(shape.fill));
  set_property(panel, "set_BorderWidth", shape.border_width);
  if (shape.border_width > 0.0f)
    set_property(panel, "set_BorderColor", color(shape.border));
  set_property(panel, "set_Opacity", shape.opacity);
}

void place_all(Tracked &entry, const Style &style, float elapsed,
               bool settled) {
  for (size_t i = 0; i < entry.pieces.size() && i < style.pieces.size(); ++i)
    if (MonoObject *panel = Reflect::Target(entry.pieces[i]))
      place(panel, style, style.pieces[i], entry.on, elapsed, settled);
}

bool build(Tracked &entry, MonoObject *frame, const Style &style) {
  if (!s_panel_class || !mono_gchandle_new_weakref)
    return false;
  for (size_t i = 0; i < style.pieces.size(); ++i) {
    MonoObject *panel = mono_object_new(mono_domain_get(), s_panel_class);
    if (!panel)
      return false;
    mono_runtime_object_init(panel);
    void *name[1] = {mono_string_new(mono_domain_get(), kPieceName)};
    call(panel, "set_Name", name, 1);
    void *child[1] = {panel};
    call(frame, "AppendChild", child, 1);
    entry.pieces.push_back(mono_gchandle_new_weakref(panel, false));
  }
  return true;
}

bool style_frame(Tracked &entry, MonoObject *frame, MonoObject *owner,
                 const Style &style) {
  const int wanted = wanted_style();
  const bool same_frame = Reflect::Target(entry.frame) == frame;
  const bool whole = same_frame && entry.style == wanted &&
                     entry.pieces.size() == style.pieces.size() &&
                     !entry.pieces.empty() &&
                     Reflect::Target(entry.pieces.front());
  if (!whole) {
    remove_pieces(entry);
    entry.style = wanted;
    if (!same_frame) {
      Reflect::Hold(entry.frame, frame);
      Reflect::FloatProperty(frame, "get_BorderWidth", &entry.frame_border);
      entry.frame_clip = boolean(frame, "get_ClipChildren", false);
    }
    if (!build(entry, frame, style)) {
      remove_pieces(entry);
      return false;
    }
    entry.on = boolean(owner, "get_Checked", false);
    entry.changed_ms = 0;
    place_all(entry, style, 0.0f, true);
  }
  set_property(frame, "set_BorderWidth", 0.0f);
  set_property(frame, "set_ClipChildren", style.clip);
  return true;
}

void strip_fill(Tracked &entry, MonoObject *fill) {
  if (Reflect::Target(entry.fill) != fill) {
    Reflect::Hold(entry.fill, fill);
    Reflect::FloatProperty(fill, "get_BorderWidth", &entry.fill_border);
  }
  set_property(fill, "set_BorderWidth", 0.0f);
}

void remember_native(bool frame, bool on, const UIColor &color) {
  const int state = on ? 1 : 0;
  float *target =
      frame ? s_native.track[state] : s_native.thumb[state];
  target[0] = color.r;
  target[1] = color.g;
  target[2] = color.b;
  target[3] = color.a;
  if (frame)
    s_native.track_known[state] = true;
  else
    s_native.thumb_known[state] = true;
}

}

void ReadNativeSwitchColors(NativeSwitchColors &out) {
  for (int state = 0; state < 2; ++state) {
    out.track_known[state] = s_native.track_known[state];
    out.thumb_known[state] = s_native.thumb_known[state];
    for (int channel = 0; channel < 4; ++channel) {
      out.track[state][channel] = s_native.track[state][channel];
      out.thumb[state][channel] = s_native.thumb[state][channel];
    }
  }
}

void Install(MonoImage *pui) {
  X5Guard::Diag::Scope scope("ToggleStyles");
  s_panel_class = pui ? mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3",
                                             "Panel")
                      : nullptr;
  if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                           "Sce.PlayStation.PUI.UI3.Panel",
                           s_panel_class != nullptr,
                           pui ? "not in PUI" : "PUI image not loaded"))
    X5Guard::Diag::FeatureOff("ToggleStyles", "UI3.Panel class not found");
}

int Current() { return wanted_style(); }

int Count() { return static_cast<int>(styles().size()) + 1; }

const char *Name(int style) {
  const Style *found = StyleAt(style);
  return found ? found->name : nullptr;
}

cJSON *PreviewJson() {
  const auto argb = [](uint32_t value) {
    char text[10];
    std::snprintf(text, sizeof(text), "#%08x", value);
    return cJSON_CreateString(text);
  };
  const auto look = [&argb](const Look &l) {
    cJSON *out = cJSON_CreateArray();
    for (const float n : {l.x, l.y, l.w, l.h})
      cJSON_AddItemToArray(out, cJSON_CreateNumber(n));
    cJSON_AddItemToArray(out, argb(l.fill));
    cJSON_AddItemToArray(out, argb(l.border));
    return out;
  };
  cJSON *all = cJSON_CreateArray();
  cJSON_AddItemToArray(all, cJSON_CreateNull());
  for (const Style &style : styles()) {
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "name", style.name);
    cJSON_AddNumberToObject(out, "w", style.width);
    cJSON_AddNumberToObject(out, "h", style.height);
    cJSON_AddBoolToObject(out, "clip", style.clip);
    cJSON *pieces = cJSON_AddArrayToObject(out, "pieces");
    for (const Piece &p : style.pieces) {
      cJSON *piece = cJSON_CreateObject();
      cJSON_AddItemToObject(piece, "off", look(p.off));
      cJSON_AddItemToObject(piece, "on", look(p.on));
      cJSON_AddNumberToObject(piece, "bw", p.border_width);
      cJSON_AddNumberToObject(piece, "s", p.seconds);
      cJSON_AddNumberToObject(piece, "d", p.delay);
      cJSON_AddItemToObject(piece, "curve", cJSON_CreateFloatArray(p.curve, 4));
      cJSON_AddNumberToObject(piece, "cs", p.color_seconds);
      cJSON_AddNumberToObject(piece, "cd", p.color_delay);
      cJSON *path = cJSON_AddArrayToObject(piece, "path");
      for (const Key &key : p.path) {
        cJSON *k = cJSON_CreateArray();
        cJSON_AddItemToArray(k, cJSON_CreateNumber(key.at));
        cJSON_AddItemToArray(k, cJSON_CreateNumber(key.dx));
        cJSON_AddItemToArray(path, k);
      }
      cJSON_AddNumberToObject(piece, "ps", p.path_seconds);
      cJSON_AddBoolToObject(piece, "dip", p.dip);
      cJSON_AddBoolToObject(piece, "snap", p.snap_off);
      cJSON_AddItemToArray(pieces, piece);
    }
    cJSON_AddItemToArray(all, out);
  }
  return all;
}

bool OnPanelBackground(MonoObject *panel, UIColor &color) {
  if (s_own_calls > 0)
    return true;
  if (!panel || !s_panel_class || !shellui_hooks_are_ready())
    return false;
  ++s_own_calls;
  bool styled = false;
  bool hide = false;
  MonoString *name = nullptr;
  if (!Reflect::Read(panel, "get_Name", &name))
    name = reinterpret_cast<MonoString *>(call(panel, "get_Name"));
  const bool frame = MonoText::EqualsAscii(name, "CheckBoxFrame");
  if (frame || MonoText::EqualsAscii(name, "CheckBoxFill")) {
    MonoObject *owner = switch_of(panel);
    if (owner) {
      const bool on = boolean(owner, "get_Checked", false);
      remember_native(frame, on, color);
      styled = true;
      const Style *style = chosen();
      if (Tracked *entry =
              style && mono_gchandle_new_weakref ? tracked_switch(owner)
                                                 : nullptr) {
        s_color_space = color.color_space;
        (frame ? entry->frame_color : entry->fill_color) = color;
        if (frame) {
          hide = style_frame(*entry, panel, owner, *style);
        } else {
          strip_fill(*entry, panel);
          hide = true;
        }
      }
      if (hide)
        color.a = 0.0f;
    }
  }
  --s_own_calls;
  return styled;
}

void Tick() {
  if (s_tracked.empty())
    return;
  const Style *style = chosen();
  if (!style) {
    ++s_own_calls;
    for (Tracked &entry : s_tracked) {
      restore(entry);
      forget(entry);
    }
    s_tracked.clear();
    --s_own_calls;
    return;
  }
  const uint64_t now = AniketosUI::MonotonicMs();
  const int wanted = wanted_style();
  ++s_own_calls;
  for (Tracked &entry : s_tracked) {
    if (entry.pieces.empty())
      continue;
    if (entry.style != wanted) {
      MonoObject *frame = Reflect::Target(entry.frame);
      MonoObject *owner = Reflect::Target(entry.owner);
      if (frame && owner)
        style_frame(entry, frame, owner, *style);
      continue;
    }
    MonoObject *frame = Reflect::Target(entry.frame);
    MonoObject *owner = nullptr;
    if (frame && !Reflect::Read(frame, "get_Parent", &owner))
      owner = call(frame, "get_Parent");
    if (!owner)
      continue;
    bool on = entry.on;
    if (!Reflect::Read(owner, "get_Checked", &on))
      on = boolean(owner, "get_Checked", entry.on);
    if (on != entry.on) {
      entry.on = on;
      entry.changed_ms = now;
    }
    if (!entry.changed_ms)
      continue;
    const float elapsed = static_cast<float>(now - entry.changed_ms) / 1000.0f;
    const bool done = elapsed >= longest(*style);
    place_all(entry, *style, elapsed, done);
    if (done)
      entry.changed_ms = 0;
  }
  --s_own_calls;
}

}
