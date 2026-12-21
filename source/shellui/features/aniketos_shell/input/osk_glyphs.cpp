#include "aniketos_shell/input/osk_glyphs.hpp"

#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/detour.h>
#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <cstdint>
#include <fcntl.h>
#include <initializer_list>
#include <string>
#include <unistd.h>
#include <vector>

namespace OskGlyphs {
namespace {

namespace Reflect = AniketosUI::Reflect;
using Reflect::FieldValue;
using Reflect::Target;

constexpr const char *kImage = "Sce.Vsh.ShellUI.Ime";
constexpr const char *kSpace = "Sce.Vsh.ShellUI.Ime";
constexpr const char *kPuiSpace = "Sce.PlayStation.PUI.UI3";
constexpr int kMaxInstallTries = 600;
constexpr const char *kOff = ANIKETOS_DIST_USER_DATA_ROOT "/no_osk_glyphs";
constexpr const char *kPending =
    ANIKETOS_DIST_USER_DATA_ROOT "/osk_glyphs_pending";

constexpr int32_t kGlyphKeyType = 0x60;
constexpr int32_t kShift = 2;
constexpr int32_t kSpaceKey = 7;
constexpr int32_t kBackspace = 9;
constexpr int32_t kCaretFirst = 10;
constexpr int32_t kCaretLast = 13;
constexpr int32_t kDelete = 17;
constexpr int32_t kEnter = 22;
constexpr int32_t kClose = 27;
constexpr int32_t kAccentList = 4;
constexpr int32_t kControlNone = 0x10000;
constexpr uint32_t kKeycodeValid = 0x1;
constexpr uint32_t kKeyDown = 1;
constexpr int32_t kConfirm = 5;
constexpr int kMinPageKeys = 20;
constexpr char kKeyLabel[] = "\xEF\xA2\x92";

constexpr uint16_t kGlyphs[] = {
#include "osk_glyph_table.inc"
};
constexpr int kGlyphCount =
    static_cast<int>(sizeof(kGlyphs) / sizeof(kGlyphs[0]));

MonoObject *call(MonoObject *object, const char *name, void **args = nullptr,
                 int count = 0) {
  MonoMethod *method = Reflect::MethodOf(object, name, count);
  if (!method)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(method, object, args, &exception);
  if (exception)
    return nullptr;
  return value;
}

template <typename T> T unboxed(MonoObject *boxed, T fallback) {
  return boxed ? *static_cast<T *>(mono_object_unbox(boxed)) : fallback;
}

template <typename T>
T value_field(MonoObject *object, const char *name, T fallback) {
  return unboxed<T>(FieldValue(object, name), fallback);
}

void set_field(MonoObject *object, const char *name, void *value) {
  if (MonoClassField *field = Reflect::FindField(object, name))
    mono_field_set_value(object, field, value);
}

int count_of(MonoObject *collection) {
  return unboxed<int32_t>(call(collection, "get_Count"), 0);
}

MonoObject *item_at(MonoObject *list, int32_t index) {
  void *args[1] = {&index};
  return call(list, "get_Item", args, 1);
}

void add_to(MonoObject *list, MonoObject *item) {
  void *args[1] = {item};
  call(list, "Add", args, 1);
}

uintptr_t array_length(MonoObject *array) {
  return array ? *reinterpret_cast<uintptr_t *>(
                     reinterpret_cast<char *>(array) + 3 * sizeof(void *))
               : 0;
}

MonoObject *array_item(MonoObject *array, uintptr_t index) {
  return reinterpret_cast<MonoObject **>(reinterpret_cast<char *>(array) +
                                         4 * sizeof(void *))[index];
}

MonoObject *make(MonoClass *klass, void **args, int count) {
  MonoMethod *constructor =
      klass ? mono_class_get_method_from_name(klass, ".ctor", count) : nullptr;
  MonoObject *object =
      constructor ? mono_object_new(mono_domain_get(), klass) : nullptr;
  if (!object)
    return nullptr;
  MonoObject *exception = nullptr;
  mono_runtime_invoke(constructor, object, args, &exception);
  if (exception)
    return nullptr;
  return object;
}

MonoObject *empty_like(MonoObject *list) {
  return list ? make(mono_object_get_class(list), nullptr, 0) : nullptr;
}

MonoString *managed(const std::string &text) {
  return mono_string_new(mono_domain_get(), text.c_str());
}

std::string utf8_of(uint16_t unit) {
  const char text[3] = {static_cast<char>(0xe0 | (unit >> 12)),
                        static_cast<char>(0x80 | ((unit >> 6) & 0x3f)),
                        static_cast<char>(0x80 | (unit & 0x3f))};
  return std::string(text, 3);
}

std::string label_of(MonoObject *key) {
  return Mono_to_String(
      reinterpret_cast<MonoString *>(FieldValue(key, "LabelText")));
}

MonoImage *s_image = nullptr;
MonoClass *s_function_keytop = nullptr;
uint32_t s_main_presenter = 0;
uint32_t s_key = 0;
uint32_t s_key_model = 0;
int s_page = -1;
int s_pages = 0;
unsigned s_applied_pages = 0;
bool s_enabled = true;
int s_pending_marker_frames = -1;

bool active() { return s_enabled && g_settings.osk_glyph_key; }

MonoObject *glyph_key(MonoObject *letter, uint16_t glyph) {
  MonoObject *letter_events = FieldValue(letter, "KeyEvents");
  MonoObject *event =
      letter_events && count_of(letter_events) ? item_at(letter_events, 0)
                                               : nullptr;
  MonoObject *letter_codes = event ? FieldValue(event, "KeycodeInfo") : nullptr;
  MonoObject *code =
      letter_codes && count_of(letter_codes) ? item_at(letter_codes, 0)
                                             : nullptr;
  MonoObject *key = mono_object_clone(letter);
  MonoObject *events = empty_like(letter_events);
  MonoObject *our_event = event ? mono_object_clone(event) : nullptr;
  MonoObject *codes = empty_like(letter_codes);
  if (!key || !events || !our_event || !codes)
    return nullptr;
  MonoString *text = managed(utf8_of(glyph));
  if (code) {
    MonoObject *our_code = mono_object_clone(code);
    if (!our_code)
      return nullptr;
    uint16_t character = glyph;
    uint16_t keycode = 0;
    uint32_t state = value_field<uint32_t>(code, "State", 0) & ~kKeycodeValid;
    set_field(our_code, "Character", &character);
    set_field(our_code, "Keycode", &keycode);
    set_field(our_code, "State", &state);
    add_to(codes, our_code);
  }
  set_field(our_event, "TextToSend", text);
  set_field(our_event, "KeycodeInfo", codes);
  add_to(events, our_event);
  set_field(key, "LabelText", text);
  set_field(key, "KeyEvents", events);
  return key;
}

MonoObject *blank_key(MonoObject *keymap) {
  int32_t accents = kAccentList;
  MonoObject *list = nullptr;
  void *args[2] = {&accents, &list};
  if (!keymap ||
      !unboxed<bool>(call(keymap, "GetKeycodeInfoList", args, 2), false))
    return nullptr;
  for (uintptr_t i = array_length(list); i-- > 0;) {
    MonoObject *key = array_item(list, i);
    if (key && label_of(key).empty())
      return key;
  }
  return nullptr;
}

MonoObject *key_info(MonoObject *keytop) {
  return call(call(keytop, "get_KeyInfo"), "get_Value");
}

void set_key_info(MonoObject *keytop, MonoObject *info) {
  void *args[1] = {info};
  call(call(keytop, "get_KeyInfo"), "set_Value", args, 1);
}

void show_page(MonoObject *model) {
  MonoObject *keytops = call(model, "get_KeytopList");
  const int count = count_of(keytops);
  std::vector<MonoObject *> slots;
  std::vector<MonoObject *> letters;
  for (int i = 0; i < count; ++i) {
    MonoObject *keytop = item_at(keytops, i);
    MonoObject *info = keytop ? key_info(keytop) : nullptr;
    if (info && !label_of(info).empty() &&
        count_of(FieldValue(info, "KeyEvents")) > 0) {
      slots.push_back(keytop);
      letters.push_back(info);
    }
  }
  const int size = static_cast<int>(slots.size());
  if (size < kMinPageKeys) {
    s_page = -1;
    return;
  }
  s_pages = (kGlyphCount + size - 1) / size;
  if (s_page >= s_pages) {
    s_page = -1;
    return;
  }
  MonoObject *blank = blank_key(call(model, "get_CurrentKeymapModel"));
  int first = s_page * size;
  if (!blank && first + size > kGlyphCount)
    first = kGlyphCount > size ? kGlyphCount - size : 0;
  for (int j = 0; j < size; ++j) {
    const int at = first + j;
    MonoObject *key =
        at < kGlyphCount ? glyph_key(letters[j], kGlyphs[at]) : blank;
    if (key)
      set_key_info(slots[j], key);
  }
  ++s_applied_pages;
}

void show_label() {
  MonoObject *key = Target(s_key);
  if (!key)
    return;
  const std::string label =
      s_page < 0 ? std::string(kKeyLabel)
                 : std::to_string(s_page + 1) + "/" + std::to_string(s_pages);
  void *args[1] = {managed(label)};
  call(key, "set_Text", args, 1);
}

void refresh_keys() {
  MonoObject *presenter = Target(s_main_presenter);
  MonoObject *model = FieldValue(presenter, "_model");
  if (!model)
    return;
  int32_t type = unboxed<int32_t>(call(model, "get_CurrentListType"), 0);
  bool keytop_only = true;
  void *args[2] = {&type, &keytop_only};
  const unsigned before = s_applied_pages;
  call(presenter, "ChangePanel", args, 2);
  if (s_page >= 0 && s_applied_pages == before) {
    void *update_args[1] = {&type};
    call(model, "UpdateKeycodeInfo", update_args, 1);
  }
}

void leave_pages(bool refresh) {
  s_page = -1;
  show_label();
  if (refresh)
    refresh_keys();
}

void next_page() {
  if (!Target(s_main_presenter))
    return;
  s_page = s_page < 0 ? 0 : s_page + 1;
  refresh_keys();
  show_label();
}

std::string without_glyphs(const std::string &text, int *count) {
  std::string out;
  int glyphs = 0;
  for (size_t i = 0; i < text.size();) {
    const unsigned char lead = static_cast<unsigned char>(text[i]);
    size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    if (i + length > text.size())
      length = text.size() - i;
    uint32_t code = 0;
    if (length == 3) {
      code = ((lead & 0x0fu) << 12) |
             ((static_cast<unsigned char>(text[i + 1]) & 0x3fu) << 6) |
             (static_cast<unsigned char>(text[i + 2]) & 0x3fu);
    }
    if (length == 3 && code >= 0xe000 && code <= 0xf8ff)
      ++glyphs;
    else
      out.append(text, i, length);
    i += length;
  }
  if (count)
    *count = glyphs;
  return out;
}

uint32_t s_preedit_field = 0;
std::string s_preedit;
int s_preedit_glyphs = 0;
uint32_t s_preedit_caret = 0;
int32_t s_preedit_clause_start = 0;
int32_t s_preedit_clause_end = 0;
int64_t s_frame = 0;
int64_t s_bare_frame = -1;

void forget_preedit() {
  Reflect::Release(s_preedit_field);
  s_preedit.clear();
  s_preedit_glyphs = 0;
  s_preedit_caret = 0;
  s_preedit_clause_start = s_preedit_clause_end = 0;
  s_bare_frame = -1;
}

using UpdatePreedit = void (*)(MonoObject *, MonoString *, uint32_t, int32_t,
                               int32_t);
UpdatePreedit s_update_preedit = nullptr;
using UpdatePreedit2 = void (*)(MonoObject *, MonoString *, uint32_t);
UpdatePreedit2 s_update_preedit2 = nullptr;

void original_update(MonoObject *text_field, MonoString *text, uint32_t caret,
                     int32_t start, int32_t end) {
  if (s_update_preedit)
    s_update_preedit(text_field, text, caret, start, end);
  else
    s_update_preedit2(text_field, text, caret);
}

void update_preedit_hook(MonoObject *text_field, MonoString *text,
                         uint32_t caret, int32_t start, int32_t end) {
  original_update(text_field, text, caret, start, end);
  if (!active()) {
    forget_preedit();
    return;
  }
  if (!text_field)
    return;
  const std::string typed = Mono_to_String(text);
  int glyphs = 0;
  const std::string plain = without_glyphs(typed, &glyphs);
  const bool ours = Target(s_preedit_field) == text_field;
  if (glyphs) {
    Reflect::Hold(s_preedit_field, text_field);
    s_preedit = typed;
    s_preedit_glyphs = glyphs;
    s_preedit_caret = caret;
    s_preedit_clause_start = start;
    s_preedit_clause_end = end;
    s_bare_frame = -1;
  } else if (ours && plain == without_glyphs(s_preedit, nullptr)) {
    s_bare_frame = s_frame;
  } else if (ours) {
    forget_preedit();
  }
}

void update_preedit2_hook(MonoObject *text_field, MonoString *text,
                          uint32_t caret) {
  update_preedit_hook(text_field, text, caret, 0, 0);
}

using ConfirmPreedit = void (*)(MonoObject *, MonoString *, bool);
ConfirmPreedit s_confirm_preedit = nullptr;
using ConfirmPreedit1 = void (*)(MonoObject *, MonoString *);
ConfirmPreedit1 s_confirm_preedit1 = nullptr;

void confirm_preedit_hook(MonoObject *text_field, MonoString *text,
                          bool by_ime) {
  MonoString *confirmed = text;
  if (!active()) {
    forget_preedit();
  } else if (text_field && Target(s_preedit_field) == text_field) {
    const std::string got = Mono_to_String(text);
    int glyphs = 0;
    without_glyphs(got, &glyphs);
    if (s_preedit_glyphs && !glyphs &&
        (s_bare_frame < 0 || s_bare_frame == s_frame) &&
        got == without_glyphs(s_preedit, nullptr)) {
      confirmed = managed(s_preedit);
      original_update(text_field, confirmed, s_preedit_caret,
                      s_preedit_clause_start, s_preedit_clause_end);
    }
    forget_preedit();
  }
  if (s_confirm_preedit)
    s_confirm_preedit(text_field, confirmed, by_ime);
  else
    s_confirm_preedit1(text_field, confirmed);
}

void confirm_preedit1_hook(MonoObject *text_field, MonoString *text) {
  confirm_preedit_hook(text_field, text, true);
}

constexpr int32_t kEnableUnicodeEmoji = 0x00040000;
constexpr int32_t kPasswordMode = 0x00000004;
using CreateImeOptions = int32_t (*)(MonoObject *);
CreateImeOptions s_create_ime_options = nullptr;

int32_t create_ime_options_hook(MonoObject *text_field) {
  int32_t options = s_create_ime_options(text_field);
  if (s_enabled && g_settings.osk_emoji && !(options & kPasswordMode))
    options |= kEnableUnicodeEmoji;
  return options;
}

using AddArea = void (*)(MonoObject *, uint64_t, uint64_t, uint64_t);
AddArea s_add_area = nullptr;

void add_area_hook(MonoObject *panel, uint64_t type, uint64_t option,
                   uint64_t lang) {
  s_add_area(panel, type, option, lang);
  s_page = -1;
  if (!panel || !active())
    return;
  MonoObject *layouts = FieldValue(panel, "_layoutInfoList");
  const int count = count_of(layouts);
  int shift = -1;
  for (int i = 0; i < count; ++i) {
    const int32_t button =
        value_field<int32_t>(item_at(layouts, i), "ButtonType", -1);
    if (button == kGlyphKeyType)
      return;
    if (button == kShift && shift < 0)
      shift = i;
  }
  MonoObject *info = shift >= 0 ? item_at(layouts, shift) : nullptr;
  if (!info)
    return;
  float grow = value_field<float>(info, "FrexGrow", 0.0f);
  if (grow < 2.0f)
    return;
  int32_t our_type = kGlyphKeyType;
  float share = 1.0f;
  int32_t area = value_field<int32_t>(info, "AreaType", 0);
  void *args[3] = {&our_type, &share, &area};
  MonoObject *ours = make(mono_object_get_class(info), args, 3);
  if (!ours)
    return;
  if (s_pending_marker_frames < 0) {
    const int fd = open(kPending, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
      close(fd);
    s_pending_marker_frames = 300;
  }
  grow -= 1.0f;
  set_field(info, "FrexGrow", &grow);
  int32_t at = shift + 1;
  void *insert_args[2] = {&at, ours};
  call(layouts, "Insert", insert_args, 2);
}

MonoObject *make_key_model(MonoObject *map) {
  MonoClass *info_class = mono_class_from_name(s_image, kSpace, "KeytopInfo");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "KeytopInfo",
                      info_class != nullptr, kSpace, "OSK");
  int32_t shift = kShift;
  void *shift_args[1] = {&shift};
  MonoObject *shift_model = call(map, "get_Item", shift_args, 1);
  MonoObject *shift_info = shift_model ? key_info(shift_model) : nullptr;
  MonoObject *events =
      shift_info ? empty_like(FieldValue(shift_info, "KeyEvents")) : nullptr;
  if (!info_class || !events)
    return nullptr;
  int32_t texture = 0, guide = 0, our_type = kGlyphKeyType, kind = 0;
  int32_t control = kControlNone;
  void *info_args[7] = {managed(kKeyLabel), events, &texture, &guide,
                        &our_type, &kind, &control};
  MonoObject *info = make(info_class, info_args, 7);
  if (!info)
    return nullptr;
  void *model_args[1] = {info};
  return make(s_function_keytop, model_args, 1);
}

using SetBindings = void (*)(MonoObject *);
SetBindings s_set_bindings = nullptr;

void set_bindings_hook(MonoObject *presenter) {
  MonoObject *buttons =
      FieldValue(FieldValue(presenter, "_view"), "<ButtonList>k__BackingField");
  MonoObject *button = nullptr;
  for (uintptr_t i = 0, n = array_length(buttons); i < n && !button; ++i) {
    MonoObject *candidate = array_item(buttons, i);
    if (candidate &&
        value_field<int32_t>(candidate, "ButtonType", -1) == kGlyphKeyType)
      button = candidate;
  }
  MonoObject *map =
      button ? call(FieldValue(presenter, "_model"), "get_ButtonMap") : nullptr;
  int32_t our_type = kGlyphKeyType;
  void *has_args[1] = {&our_type};
  if (map && !unboxed<bool>(call(map, "ContainsKey", has_args, 1), true)) {
    if (MonoObject *model = make_key_model(map)) {
      void *set_args[2] = {&our_type, model};
      call(map, "set_Item", set_args, 2);
      Reflect::Hold(s_key_model, model);
    }
  }
  s_set_bindings(presenter);
  if (button) {
    Reflect::Hold(s_key, button);
    show_label();
  }
}

using OnPressKey = void (*)(MonoObject *, uint64_t, uint64_t, MonoObject *);
OnPressKey s_on_press = nullptr;

void on_press_hook(MonoObject *model, uint64_t event, uint64_t shortcut,
                   MonoObject *option) {
  const bool down = static_cast<uint32_t>(event) == kKeyDown;
  if (model && s_key_model && model == Target(s_key_model))
    return;
  if (s_page >= 0 && down && model &&
      mono_object_get_class(model) == s_function_keytop) {
    const int32_t type =
        value_field<int32_t>(key_info(model), "ButtonType", -1);
    const bool keeps = type == kSpaceKey || type == kBackspace ||
                       type == kDelete ||
                       (type >= kCaretFirst && type <= kCaretLast);
    if (!keeps)
      leave_pages(type != kEnter && type != kClose);
  }
  s_on_press(model, event, shortcut, option);
}

using OnKeyEvent = void (*)(MonoObject *, MonoObject *);
OnKeyEvent s_on_key_event = nullptr;

void on_key_event_hook(MonoObject *widget, MonoObject *args) {
  s_on_key_event(widget, args);
  if (!widget || !s_key || widget != Target(s_key) || !args)
    return;
  if (unboxed<int32_t>(call(args, "get_KeyType"), -1) == kConfirm &&
      unboxed<uint32_t>(call(args, "get_KeyEventType"), 0) == kKeyDown)
    next_page();
}

using UpdateKeycode = void (*)(MonoObject *, uint64_t);
UpdateKeycode s_update_keycode = nullptr;

void update_keycode_hook(MonoObject *model, uint64_t type) {
  s_update_keycode(model, type);
  if (model && s_page >= 0)
    show_page(model);
}

using ChangePanel = void (*)(MonoObject *, uint64_t, uint64_t);
ChangePanel s_change_panel = nullptr;

void change_panel_hook(MonoObject *presenter, uint64_t type, uint64_t only) {
  if (presenter && Target(s_main_presenter) != presenter) {
    Reflect::Hold(s_main_presenter, presenter);
    s_page = -1;
  }
  s_change_panel(presenter, type, only);
}

template <typename Function>
bool install(MonoImage *image, const char *space, const char *klass,
             const char *method, int params, Function *detour,
             Function *&original) {
  MonoClass *k = image ? mono_class_from_name(image, space, klass) : nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, klass, k != nullptr,
                      image ? space : "image not loaded");
  const uint64_t address =
      k ? Get_Address_of_Method(image, k, method, params) : 0;
  const bool ok =
      address && InstallDetour(address, reinterpret_cast<void *>(detour),
                               reinterpret_cast<void **>(&original));
  if (!ok)
    original = nullptr;
  return ok;
}

template <typename Function>
bool hook(MonoImage *image, const char *space, const char *klass,
          const char *method, int params, Function *detour,
          Function *&original) {
  const bool ok =
      install(image, space, klass, method, params, detour, original);
  if (!ok) {
    X5Guard::Diag::FeatureOff(
        "OSK", std::string(klass) + "." + method + "/" +
                   std::to_string(params) + " not hooked");
  }
  return ok;
}

template <typename Function>
void hook_optional(MonoImage *image, const char *klass, const char *method,
                   int params, Function *detour, Function *&original) {
  (void)install(image, kPuiSpace, klass, method, params, detour, original);
}

template <typename Function>
bool hook_shape(MonoImage *image, const char *klass, const char *method,
                std::initializer_list<const char *> types, Function *detour,
                Function *&original) {
  const int params = static_cast<int>(types.size());
  MonoClass *k =
      image ? mono_class_from_name(image, kPuiSpace, klass) : nullptr;
  MonoMethod *found = Reflect::DeclaredMethod(k, method, params);
  if (found && !Reflect::HasSignature(found, types)) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                        (std::string(klass) + "." + method + "/" +
                         std::to_string(params))
                            .c_str(),
                        false, "parameter types differ");
    return false;
  }
  return install(image, kPuiSpace, klass, method, params, detour, original);
}

bool s_installed = false;
int s_install_tries = 0;
int s_tick_counter = 0;

}

void Install() {
  if (s_installed)
    return;
  X5Guard::Diag::Scope scope("OSK");
  if (if_exists(kOff)) {
    s_installed = true;
    return;
  }
  MonoImage *image = Reflect::LoadedImage(kImage);
  if (!image) {
    ++s_install_tries;
    return;
  }
  s_installed = true;
  if (if_exists(kPending)) {
    unlink(kPending);
    s_enabled = false;
    X5Guard::Diag::FeatureOff(
        "OSK", "the last ShellUI run stopped while the glyph key was laid out");
    return;
  }
  s_image = image;
  s_function_keytop =
      mono_class_from_name(image, kSpace, "FunctionKeytopModel");
  if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "FunctionKeytopModel",
                           s_function_keytop != nullptr, kSpace)) {
    X5Guard::Diag::FeatureOff("OSK", "FunctionKeytopModel class missing");
  }
  if (!s_function_keytop ||
      !hook(image, kSpace, "KeytopModel", "OnPressKey", 3, on_press_hook,
            s_on_press) ||
      !hook(image, kSpace, "MainKeyAreaPresenter", "ChangePanel", 2,
            change_panel_hook, s_change_panel) ||
      !hook(image, kSpace, "MainKeyAreaModel", "UpdateKeycodeInfo", 1,
            update_keycode_hook, s_update_keycode) ||
      !hook(image, kSpace, "FunctionKeyAreaPresenter", "SetBindings", 0,
            set_bindings_hook, s_set_bindings))
    return;
  MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
  if (!hook(pui, kPuiSpace, "Widget", "OnKeyEvent", 1, on_key_event_hook,
            s_on_key_event))
    return;
  bool newest = false;
  {
    X5Guard::Diag::Probe probe;
    newest = hook_shape(pui, "TextField", "UpdatePreedit",
                        {"System.String", "System.UInt32", "System.Int32",
                         "System.Int32"},
                        update_preedit_hook, s_update_preedit);
  }
  if (!newest) {
    hook_shape(pui, "TextField", "UpdatePreedit",
               {"System.String", "System.UInt32"}, update_preedit2_hook,
               s_update_preedit2);
  }
  {
    X5Guard::Diag::Probe probe;
    newest = hook_shape(pui, "TextField", "ConfirmPreedit",
                        {"System.String", "System.Boolean"},
                        confirm_preedit_hook, s_confirm_preedit);
  }
  if (!newest) {
    hook_shape(pui, "TextField", "ConfirmPreedit", {"System.String"},
               confirm_preedit1_hook, s_confirm_preedit1);
  }
  hook_optional(pui, "TextFieldEditIme", "CreateImeOptions", 1,
                create_ime_options_hook, s_create_ime_options);
  (void)hook(image, kSpace, "FunctionAreaPanel", "AddBasedOnLanguageArea", 3,
             add_area_hook, s_add_area);
}

void Tick() {
  if (s_pending_marker_frames > 0 && --s_pending_marker_frames == 0)
    unlink(kPending);
  if (s_bare_frame >= 0)
    forget_preedit();
  ++s_frame;
  if (s_installed || s_install_tries > kMaxInstallTries ||
      ++s_tick_counter % 120 != 0)
    return;
  Install();
}

bool HasGlyph(uint32_t codepoint) {
  for (int i = 0; i < kGlyphCount; ++i) {
    if (kGlyphs[i] == codepoint)
      return true;
  }
  return false;
}

}
