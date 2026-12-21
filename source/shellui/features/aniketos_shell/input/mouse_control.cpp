#include "aniketos_shell/input/mouse_control.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/core/menu_host.hpp"
#include "aniketos_shell/games/cheats_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/pui_primitives.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <ps5/kernel.h>
#include <unistd.h>

namespace MouseControl {
namespace {

namespace Pui = AniketosUI::Pui;
namespace Reflect = AniketosUI::Reflect;

struct MouseData {
  uint64_t timestamp;
  uint8_t connected;
  uint8_t padding[3];
  uint32_t buttons;
  int32_t x, y, wheel, tilt;
  uint8_t reserved[8];
};
static_assert(sizeof(MouseData) == 40, "SceMouseData");

struct OpenParam {
  uint8_t behavior;
  uint8_t reserved[7];
};
constexpr uint8_t kMerged = 0x01;

constexpr uint32_t kLeft = 0x01;
constexpr uint32_t kRight = 0x02;
constexpr uint32_t kMiddle = 0x04;
constexpr uint32_t kSideBack = 0x08;
constexpr uint32_t kSideForward = 0x10;
constexpr uint32_t kIntercepted = 0x80000000u;

struct Api {
  int (*init)() = nullptr;
  int (*open)(int, int, int, const OpenParam *) = nullptr;
  int (*read)(int, MouseData *, int) = nullptr;
  int (*close)(int) = nullptr;
};
Api s_api;
bool s_api_tried = false;
bool s_api_ready = false;
int s_handle = -1;
int s_handle_user = -1;
int s_reopen_frames = 0;
int s_absent_frames = 0;
bool s_game_had_focus = false;

void load_api() {
  s_api_tried = true;
  X5Guard::Diag::Scope scope("MouseControl");
  uint32_t module = 0;
  if (kernel_dynlib_handle(getpid(), "libSceMouse.sprx", &module) != 0) {
    X5Guard::Diag::FeatureOff("MouseControl",
                              "libSceMouse.sprx not loaded in ShellUI");
    return;
  }
  const auto resolve = [module](const char *name) {
    const intptr_t address = kernel_dynlib_dlsym(-1, module, name);
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Symbol, name, address > 0,
                        "libSceMouse.sprx");
    return address > 0 ? reinterpret_cast<void *>(address) : nullptr;
  };
  s_api.init = reinterpret_cast<decltype(s_api.init)>(resolve("sceMouseInit"));
  s_api.open = reinterpret_cast<decltype(s_api.open)>(resolve("sceMouseOpen"));
  s_api.read = reinterpret_cast<decltype(s_api.read)>(resolve("sceMouseRead"));
  s_api.close =
      reinterpret_cast<decltype(s_api.close)>(resolve("sceMouseClose"));
  if (!s_api.init || !s_api.open || !s_api.read || !s_api.close) {
    X5Guard::Diag::FeatureOff("MouseControl", "libSceMouse calls missing");
    return;
  }
  s_api_ready = true;
}

void close_mouse() {
  if (s_handle >= 0 && s_api.close)
    s_api.close(s_handle);
  s_handle = -1;
}

void open_mouse() {
  int user = -1;
  if (sceUserServiceGetForegroundUser(&user) != 0 || user < 0)
    return;
  if (s_handle >= 0 && user == s_handle_user)
    return;
  close_mouse();
  const OpenParam param{kMerged, {}};
  const int handle = s_api.open(user, 0, 0, &param);
  if (handle < 0)
    return;
  s_handle = handle;
  s_handle_user = user;
}

MonoObject *call(MonoObject *object, const char *name, int parameters,
                 void **arguments) {
  MonoObject *result = nullptr;
  return Reflect::Call(object, name, parameters, arguments, &result) ? result
                                                                     : nullptr;
}

bool bool_property(MonoObject *object, const char *getter) {
  MonoObject *value = call(object, getter, 0, nullptr);
  return value && *static_cast<bool *>(mono_object_unbox(value));
}

constexpr const char *kArrowIcon = "cxml://ui3/image_webview_pointer_cursor";
constexpr const char *kHandIcon = "cxml://ui3/image_webview_finger_cursor";
constexpr float kPointerWidth = 48.0f;
constexpr float kPointerHeight = 56.0f;
constexpr float kArrowHotX = 16.0f;
constexpr float kHandHotX = 17.0f;
constexpr float kHotY = 3.0f;
constexpr uint64_t kHideAfterMs = 5000;

Pui::Runtime s_pui;
bool s_pui_tried = false;
uint32_t s_root = 0;
uint32_t s_arrow = 0;
uint32_t s_hand = 0;
float s_width = 1920.0f;
float s_height = 1080.0f;
int s_raise_frames = 0;
bool s_drawn_hand = false;
bool s_drawn_visible = false;
float s_drawn_x = -1.0f;
float s_drawn_y = -1.0f;
float s_x = 960.0f;
float s_y = 540.0f;
uint64_t s_last_activity_ms = 0;
uint64_t s_last_move_ms = 0;
uint64_t s_last_test_ms = 0;
float s_tested_x = -1.0f;
float s_tested_y = -1.0f;
uint32_t s_buttons = 0;
bool s_over_selectable = false;
uint32_t s_hovered = 0;

bool already_held(MonoObject *, void *) { return true; }

void drop_pointer() {
  Reflect::Release(s_arrow);
  Reflect::Release(s_hand);
  Reflect::Release(s_root);
  s_drawn_visible = false;
}

MonoObject *overlay_root() {
  if (MonoObject *root = AniketosShell::HostRoot())
    return root;
  static AniketosShell::HostScene context;
  static bool context_ready = false;
  static int init_retry_frames = 0;
  static int resolve_retry_frames = 0;
  if (!context_ready) {
    if (init_retry_frames-- > 0)
      return nullptr;
    init_retry_frames = 30;
    context_ready =
        context.Initialize(getDLLimage("Sce.Vsh.ShellUI.AppSystem.dll"),
                           getDLLimage("Sce.PlayStation.PUI.dll"));
    if (!context_ready)
      return nullptr;
  }
  if (MonoObject *known = Reflect::Target(s_root))
    return known;
  if (resolve_retry_frames-- > 0)
    return nullptr;
  resolve_retry_frames = 30;
  AniketosShell::HostSnapshot host;
  return context.Resolve(host) ? host.root : nullptr;
}

bool ensure_pointer() {
  if (!s_pui_tried) {
    s_pui_tried = true;
    X5Guard::Diag::Scope scope("MouseControl");
    const bool resolved =
        Pui::Resolve(s_pui, getDLLimage("Sce.PlayStation.PUI.dll"),
                     already_held, nullptr) &&
        s_pui.image_box;
    if (!resolved) {
      s_pui = {};
      X5Guard::Diag::FeatureOff("MouseControl",
                                "PUI primitives (ImageBox) not resolved: no "
                                "pointer drawn");
    }
  }
  if (!s_pui.image_box)
    return false;
  MonoObject *root = overlay_root();
  if (!root)
    return false;
  if (Reflect::Target(s_root) == root && Reflect::Target(s_arrow) &&
      Reflect::Target(s_hand))
    return true;
  drop_pointer();
  MonoObject *arrow = Pui::CreateSystemImage(
      s_pui, root, "id_aniketos_mouse_arrow", kArrowIcon);
  MonoObject *hand =
      Pui::CreateSystemImage(s_pui, root, "id_aniketos_mouse_hand", kHandIcon);
  if (!arrow || !hand) {
    Pui::Remove(s_pui, arrow);
    Pui::Remove(s_pui, hand);
    return false;
  }
  Reflect::Hold(s_arrow, arrow, true);
  Reflect::Hold(s_hand, hand, true);
  Reflect::Hold(s_root, root);
  bool no = false;
  void *arguments[1] = {&no};
  call(arrow, "set_Focusable", 1, arguments);
  call(hand, "set_Focusable", 1, arguments);
  Reflect::FloatProperty(root, "get_Width", &s_width);
  Reflect::FloatProperty(root, "get_Height", &s_height);
  s_width = std::max(s_width, 640.0f);
  s_height = std::max(s_height, 360.0f);
  s_x = std::clamp(s_x, 0.0f, s_width - 1.0f);
  s_y = std::clamp(s_y, 0.0f, s_height - 1.0f);
  s_drawn_x = s_drawn_y = -1.0f;
  return true;
}

void raise_pointer() {
  MonoObject *root = Reflect::Target(s_root);
  if (!root)
    return;
  for (const uint32_t handle : {s_arrow, s_hand}) {
    MonoObject *widget = Reflect::Target(handle);
    if (!widget)
      continue;
    call(widget, "RemoveFromParent", 0, nullptr);
    void *child[1] = {widget};
    call(root, "AppendChild", 1, child);
  }
}

void draw_pointer(float x, float y, bool visible, bool hand) {
  MonoObject *arrow = Reflect::Target(s_arrow);
  MonoObject *finger = Reflect::Target(s_hand);
  if (!arrow || !finger)
    return;
  if (visible == s_drawn_visible && hand == s_drawn_hand && x == s_drawn_x &&
      y == s_drawn_y)
    return;
  if (visible != s_drawn_visible || hand != s_drawn_hand) {
    Pui::ImageGeometry(s_pui, arrow, x - kArrowHotX, y - kHotY, kPointerWidth,
                       kPointerHeight, visible && !hand);
    Pui::ImageGeometry(s_pui, finger, x - kHandHotX, y - kHotY, kPointerWidth,
                       kPointerHeight, visible && hand);
  } else {
    MonoObject *shown = hand ? finger : arrow;
    const float hot_x = hand ? kHandHotX : kArrowHotX;
    AniketosUI::MonoPropertyCache::Set(s_pui.image_box, shown, "X", x - hot_x);
    AniketosUI::MonoPropertyCache::Set(s_pui.image_box, shown, "Y", y - kHotY);
  }
  s_drawn_visible = visible;
  s_drawn_hand = hand;
  s_drawn_x = x;
  s_drawn_y = y;
}

struct Vector2 {
  float x, y;
};

MonoObject *selectable_at(MonoObject *scene, float x, float y) {
  Vector2 point{x, y};
  void *arguments[1] = {&point};
  MonoObject *widget = call(scene, "FindHitWidget", 1, arguments);
  for (int depth = 0; widget && depth < 40; ++depth) {
    if (bool_property(widget, "get_Focusable") &&
        bool_property(widget, "get_Enabled"))
      return widget;
    widget = call(widget, "get_Parent", 0, nullptr);
  }
  return nullptr;
}

uint32_t s_click_target = 0;
int s_click_frames = 0;
bool s_click_released = false;
bool s_confirm_held = false;
int s_confirm_release_frames = 0;

std::atomic<uint32_t> s_pad_held{0};
std::atomic<uint32_t> s_pad_down{0};
std::atomic<uint32_t> s_pad_up{0};
std::atomic<int> s_wheel{0};
std::atomic<int> s_tilt{0};
std::atomic<bool> s_active{false};
std::atomic<bool> s_circle_is_enter{false};
CaptureSink s_sink = nullptr;

uint32_t confirm_buttons() {
  return Enter | (s_circle_is_enter.load() ? Circle : Cross);
}

uint32_t back_buttons() {
  return Back | (s_circle_is_enter.load() ? Cross : Circle);
}

void press(uint32_t pad) {
  s_pad_held.fetch_or(pad);
  s_pad_down.fetch_or(pad);
}

void release(uint32_t pad) {
  const uint32_t held = s_pad_held.fetch_and(~pad) & pad;
  if (held)
    s_pad_up.fetch_or(held);
}

void release_all() {
  const uint32_t held = s_pad_held.exchange(0);
  if (held)
    s_pad_up.fetch_or(held);
  s_pad_down = 0;
  s_confirm_held = false;
  s_confirm_release_frames = 0;
  Reflect::Release(s_click_target);
}

MonoObject *test_under_pointer(bool select) {
  s_tested_x = s_x;
  s_tested_y = s_y;
  s_last_test_ms = AniketosUI::MonotonicMs();
  MonoObject *scene = SystemDialogs::FocusedScene();
  MonoObject *widget = scene ? selectable_at(scene, s_x, s_y) : nullptr;
  s_over_selectable = widget != nullptr;
  if (widget != Reflect::Target(s_hovered))
    Reflect::Hold(s_hovered, widget);
  if (select && widget && !bool_property(widget, "get_Focused")) {
    bool yes = true;
    void *arguments[1] = {&yes};
    call(widget, "SetFocus", 1, arguments);
  }
  return widget;
}

void follow_pointer(uint64_t now) {
  if (s_buttons & (kLeft | kSideForward) || s_click_target)
    return;
  if (std::fabs(s_x - s_tested_x) + std::fabs(s_y - s_tested_y) < 2.0f)
    return;
  const bool resting = now - s_last_move_ms >= 60;
  if (!resting && now - s_last_test_ms < 150)
    return;
  test_under_pointer(true);
}

void start_click() {
  MonoObject *widget = test_under_pointer(true);
  if (!widget)
    return;
  Reflect::Hold(s_click_target, widget);
  s_click_frames = 0;
  s_click_released = false;
}

void advance_click() {
  if (s_confirm_release_frames > 0 && --s_confirm_release_frames == 0) {
    release(confirm_buttons());
    s_confirm_held = false;
  }
  if (!s_click_target)
    return;
  MonoObject *widget = Reflect::Target(s_click_target);
  const bool focused = widget && bool_property(widget, "get_Focused");
  if (focused) {
    press(confirm_buttons());
    s_confirm_held = true;
    if (s_click_released)
      s_confirm_release_frames = 3;
  } else if (widget && ++s_click_frames < 8) {
    return;
  }
  Reflect::Release(s_click_target);
}

void follow_buttons(uint32_t held, uint32_t went_down) {
  const uint32_t came_up = (s_buttons | went_down) & ~held;
  s_buttons = held;
  if (went_down & (kLeft | kSideForward))
    start_click();
  if (came_up & (kLeft | kSideForward)) {
    if (s_click_target) {
      s_click_released = true;
    } else if (s_confirm_held && s_confirm_release_frames == 0) {
      release(confirm_buttons());
      s_confirm_held = false;
    }
  }
  if (went_down & (kRight | kSideBack))
    press(back_buttons());
  if ((came_up & (kRight | kSideBack)) && !(held & (kRight | kSideBack)))
    release(back_buttons());
  if (went_down & kMiddle)
    press(Option);
  if (came_up & kMiddle)
    release(Option);
}

void stand_down() {
  release_all();
  s_wheel = 0;
  s_tilt = 0;
  s_active = false;
  draw_pointer(s_x, s_y, false, s_drawn_hand);
}

}

void Tick() {
  if (!g_settings.mouse_control_enabled) {
    if (s_handle >= 0 || s_active) {
      close_mouse();
      stand_down();
    }
    return;
  }
  if (!s_api_tried)
    load_api();
  if (!s_api_ready)
    return;
  const bool game = AniketosShell::CheatsMenu::GameHasFocus();
  if (game && s_game_had_focus)
    return;
  if (--s_reopen_frames <= 0) {
    s_reopen_frames = 120;
    open_mouse();
  }
  if (s_handle < 0) {
    if (s_active)
      stand_down();
    return;
  }
  if (s_absent_frames > 0 && --s_absent_frames > 0)
    return;

  MouseData samples[64];
  const int count = s_api.read(s_handle, samples, 64);
  if (count < 0) {
    close_mouse();
    stand_down();
    return;
  }
  int dx = 0, dy = 0, wheel = 0, tilt = 0;
  uint32_t buttons = s_buttons, went_down = 0;
  bool connected = false, intercepted = false;
  for (int i = 0; i < count; ++i) {
    const MouseData &sample = samples[i];
    if (!sample.connected)
      continue;
    connected = true;
    if (sample.buttons & kIntercepted) {
      intercepted = true;
      continue;
    }
    dx += sample.x;
    dy += sample.y;
    wheel += sample.wheel;
    tilt += sample.tilt;
    went_down |= sample.buttons & ~buttons;
    buttons = sample.buttons;
  }
  const uint64_t now = AniketosUI::MonotonicMs();
  const bool coming_back = s_game_had_focus;
  s_game_had_focus = game;
  s_absent_frames = count > 0 && !connected ? 30 : 0;
  if (intercepted || (count > 0 && !connected) || game || coming_back) {
    if (s_active)
      stand_down();
    return;
  }
  if (dx || dy || wheel || tilt || went_down || buttons != s_buttons)
    s_last_activity_ms = now;
  if (s_sink) {
    s_sink(buttons & 0xff, went_down & 0xff, wheel, tilt);
    s_buttons = buttons;
    return;
  }
  if (!s_last_activity_ms)
    return;
  if (!ensure_pointer()) {
    if (s_active)
      stand_down();
    s_buttons = buttons;
    return;
  }
  s_active = true;

  if (dx || dy) {
    const float distance = std::sqrt(static_cast<float>(dx * dx + dy * dy));
    const float speed = 1.0f + std::min(distance / 25.0f, 1.5f);
    s_x =
        std::clamp(s_x + static_cast<float>(dx) * speed, 0.0f, s_width - 1.0f);
    s_y =
        std::clamp(s_y + static_cast<float>(dy) * speed, 0.0f, s_height - 1.0f);
    s_last_move_ms = now;
  }
  const bool visible = now - s_last_activity_ms < kHideAfterMs;
  if (visible && --s_raise_frames <= 0) {
    s_raise_frames = 60;
    raise_pointer();
  }
  draw_pointer(s_x, s_y, visible, s_over_selectable);
  if (AniketosShell::ShouldSuppressShellInput()) {
    release_all();
    s_buttons = buttons;
    return;
  }
  if (wheel)
    s_wheel.fetch_add(wheel);
  if (tilt)
    s_tilt.fetch_add(tilt);
  follow_buttons(buttons, went_down);
  follow_pointer(now);
  advance_click();
}

void FilterPad(GamePadData &data) {
  if (data.Buttons & Enter)
    s_circle_is_enter = (data.Buttons & Circle) != 0;
  static uint32_t notch_release = 0;
  if (!s_active.load()) {
    const uint32_t released = s_pad_up.exchange(0) | notch_release;
    notch_release = 0;
    if (released)
      data.ButtonsUp = static_cast<GamePadButtons>(data.ButtonsUp | released);
    return;
  }
  uint32_t held = s_pad_held.load();
  uint32_t down = s_pad_down.exchange(0);
  uint32_t up = s_pad_up.exchange(0);
  if (notch_release) {
    up |= notch_release;
    notch_release = 0;
  } else if (const int notches = s_wheel.load(); notches != 0) {
    const uint32_t key = notches > 0 ? Up : Down;
    s_wheel.fetch_add(notches > 0 ? -1 : 1);
    held |= key;
    down |= key;
    notch_release = key;
  } else if (const int tilts = s_tilt.load(); tilts != 0) {
    const uint32_t key = tilts > 0 ? Right : Left;
    s_tilt.fetch_add(tilts > 0 ? -1 : 1);
    held |= key;
    down |= key;
    notch_release = key;
  }
  if (!held && !down && !up)
    return;
  data.Buttons = static_cast<GamePadButtons>(data.Buttons | held | down);
  data.ButtonsDown = static_cast<GamePadButtons>(data.ButtonsDown | down);
  data.ButtonsUp = static_cast<GamePadButtons>(data.ButtonsUp | up);
}

void SetCaptureSink(CaptureSink sink) {
  if (sink)
    stand_down();
  s_sink = sink;
}

}
