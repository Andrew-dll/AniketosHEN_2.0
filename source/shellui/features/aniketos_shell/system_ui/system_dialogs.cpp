#include "aniketos_shell/system_ui/system_dialogs.hpp"

#include "aniketos_ui/home_scene.hpp"
#include "system_dialogs_internal.hpp"
#include "x5guard/diag.hpp"

#include <cstring>
#include <initializer_list>

namespace SystemDialogs {
namespace {

constexpr const char *kPuiImageName = "Sce.PlayStation.PUI.dll";
constexpr size_t kMaxExceptionTextLength = 240;

uint32_t s_alert_handle = 0;
uint64_t s_alert_serial = 0;
uint32_t s_prompt_handle = 0;
uint64_t s_prompt_token = 0;
uint64_t s_prompt_next_token = 0;

MonoClass *find_class(const char *name_space, const char *name) {
  MonoImage *image = getDLLimage(kPuiImageName);
  return image ? mono_class_from_name(image, name_space, name) : nullptr;
}

MonoObject *create_spannable(const std::string &text) {
  static MonoMethod *create_method = nullptr;
  if (!create_method) {
    if (MonoClass *klass = ui3_class("SpannableText"))
      create_method = find_method_taking(klass, "Create", 1, "System.String");
  }
  if (!create_method)
    return nullptr;
  void *arguments[1] = {managed_string(text)};
  MonoObject *exception = nullptr;
  MonoObject *value =
      mono_runtime_invoke(create_method, nullptr, arguments, &exception);
  return exception ? nullptr : value;
}

struct DialogText {
  const char *setter;
  const std::string &text;
};

bool open_dialog(const char *name, void **arguments, int count,
                 std::initializer_list<DialogText> texts, MonoObject *scene,
                 uint32_t &handle, Failure &result) {
  MonoClass *klass = ui3_class(name);
  if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                           "Sce.PlayStation.PUI.UI3 dialog class",
                           klass != nullptr, name))
    return result.fail(std::string("UI3.") + name + " not found");
  if (!scene)
    scene = host_scene();
  if (!scene)
    return result.fail("no Home scene to open the dialog on");
  MonoMethod *constructor = Reflect::MethodOf(klass, ".ctor", count);
  if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, "UI3 dialog .ctor",
                           constructor != nullptr,
                           std::string(name) + "/" + std::to_string(count)))
    return result.fail(std::string(name) + " constructor not found");
  MonoObject *dialog = mono_object_new(mono_domain_get(), klass);
  if (!dialog)
    return result.fail(std::string(name) + " allocation failed");
  MonoObject *exception = nullptr;
  mono_runtime_invoke(constructor, dialog, arguments, &exception);
  if (exception)
    return result.fail(std::string(name) + "..ctor: " +
                       exception_text(exception));
  for (const DialogText &text : texts)
    set_text_property(dialog, text.setter, text.text);
  if (!checked_call(dialog, "Open", scene, result))
    return false;
  Reflect::Hold(handle, dialog, true);
  return true;
}

}

std::string exception_text(MonoObject *exception) {
  if (!exception)
    return {};
  MonoObject *to_string_exception = nullptr;
  MonoString *text_object =
      mono_object_to_string(exception, &to_string_exception);
  if (to_string_exception || !text_object)
    return "managed exception";
  std::string text = Mono_to_String(text_object);
  if (text.size() > kMaxExceptionTextLength)
    text.resize(kMaxExceptionTextLength);
  return text;
}

MonoClass *ui3_class(const char *name) {
  return find_class(kUi3, name);
}

MonoMethod *find_method_taking(MonoClass *klass, const char *name,
                               int parameters, const char *first_type) {
  void *method_iterator = nullptr;
  while (MonoMethod *method = mono_class_get_methods(klass, &method_iterator)) {
    if (std::strcmp(mono_method_get_name(method), name) != 0)
      continue;
    MonoMethodSignature *signature = mono_method_signature(method);
    if (!signature ||
        static_cast<int>(mono_signature_get_param_count(signature)) !=
            parameters)
      continue;
    void *parameter_iterator = nullptr;
    MonoType *first_parameter =
        mono_signature_get_params(signature, &parameter_iterator);
    char *type_name =
        first_parameter ? mono_type_get_name(first_parameter) : nullptr;
    if (!type_name)
      continue;
    const bool matches = std::strcmp(type_name, first_type) == 0;
    if (mono_free)
      mono_free(type_name);
    if (matches)
      return method;
  }
  return nullptr;
}

MonoMethod *from_string_operator(const char *config_class) {
  MonoClass *klass = ui3_class(config_class);
  return klass ? find_method_taking(klass, "op_Implicit", 1, "System.String")
               : nullptr;
}

MonoObject *config_from_text(MonoMethod *from_text, const std::string &text,
                             MonoObject **exception) {
  void *arguments[1] = {managed_string(text)};
  return mono_runtime_invoke(from_text, nullptr, arguments, exception);
}

MonoString *managed_string(const std::string &text) {
  return mono_string_new(mono_domain_get(), text.c_str());
}

MonoObject *create(MonoClass *klass) {
  if (!klass || !mono_class_get_method_from_name(klass, ".ctor", 0))
    return nullptr;
  MonoObject *object = mono_object_new(mono_domain_get(), klass);
  if (object)
    mono_runtime_object_init(object);
  return object;
}

MonoObject *new_list_for(MonoObject *owner, const char *getter) {
  MonoMethod *method = Reflect::MethodOf(owner, getter, 0);
  MonoMethodSignature *signature =
      method ? mono_method_signature(method) : nullptr;
  MonoType *return_type =
      signature ? mono_signature_get_return_type(signature) : nullptr;
  if (!return_type)
    return nullptr;
  using ClassFromType = MonoClass *(*)(MonoType *);
  static ClassFromType class_from_type = nullptr;
  if (!class_from_type)
    class_from_type = reinterpret_cast<ClassFromType>(
        libmono_symbol("mono_class_from_mono_type"));
  return class_from_type ? create(class_from_type(return_type)) : nullptr;
}

bool checked_call(MonoObject *object, const char *name, void *argument,
                  Failure &result) {
  MonoMethod *method = Reflect::MethodOf(object, name, 1);
  if (!method) {
    const char *class_name =
        object ? mono_class_get_name(mono_object_get_class(object)) : "null";
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, "UI3 dialog method", false,
                        std::string(name) + "/1 on " + class_name);
    return result.fail(std::string("no method ") + name);
  }
  void *arguments[1] = {argument};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(method, object, arguments, &exception);
  if (exception)
    return result.fail(std::string(name) + ": " + exception_text(exception));
  return true;
}

MonoObject *property_object(MonoObject *object, const char *getter) {
  MonoObject *value = nullptr;
  if (!Reflect::Call(object, getter, 0, nullptr, &value))
    return nullptr;
  return value;
}

void set_property(MonoObject *object, const char *setter, void *value) {
  void *arguments[1] = {value};
  Reflect::Call(object, setter, 1, arguments);
}

void set_text_property(MonoObject *object, const char *setter,
                       const std::string &text) {
  if (text.empty())
    return;
  if (MonoObject *value = create_spannable(text))
    set_property(object, setter, value);
}

void decorate_row(MonoObject *config, const std::string &icon, bool enabled) {
  if (!icon.empty())
    set_property(config, "set_IconUri", managed_string(icon));
  if (!enabled) {
    bool value = false;
    set_property(config, "set_Enabled", &value);
  }
}

MonoObject *host_scene() {
  return property_object(AniketosUI::HomeScene::Root(), "get_ParentScene");
}

MonoObject *FocusedScene() {
  MonoClass *application_class =
      find_class("Sce.PlayStation.PUI", "Application");
  MonoMethod *get_instance =
      application_class
          ? mono_class_get_method_from_name(application_class, "get_Instance",
                                            0)
          : nullptr;
  if (!get_instance)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *application =
      mono_runtime_invoke(get_instance, nullptr, nullptr, &exception);
  return exception ? nullptr
                   : property_object(application, "get_FocusActiveScene");
}

bool ShowAlert(const AlertOptions &options, std::string *failure,
               MonoObject *scene) {
  Failure result{failure};
  int32_t style = static_cast<int32_t>(options.style);
  void *arguments[1] = {&style};
  if (!open_dialog("AlertDialog", arguments, 1,
                   {{"set_DialogTitle", options.title},
                    {"set_Message", options.message},
                    {"set_PositiveButtonTitle", options.positive},
                    {"set_NegativeButtonTitle", options.negative},
                    {"set_NeutralButtonTitle", options.neutral},
                    {"set_SecondNeutralButtonTitle", options.second_neutral},
                    {"set_CheckBoxTitle", options.check_box}},
                   scene, s_alert_handle, result))
    return false;
  ++s_alert_serial;
  return true;
}

bool PollAlert(int *button_out) {
  int32_t button = 0;
  if (!button_out ||
      !property_value(Reflect::Target(s_alert_handle), "get_Result", &button))
    return false;
  *button_out = button;
  Reflect::Release(s_alert_handle);
  return true;
}

bool AlertPending() {
  int32_t button = 0;
  MonoObject *alert = Reflect::Target(s_alert_handle);
  return alert && !property_value(alert, "get_Result", &button);
}

uint64_t AlertSerial() { return s_alert_serial; }

bool ShowPrompt(const PromptOptions &options, std::string *failure,
                MonoObject *scene, uint64_t *token) {
  Failure result{failure};
  void *arguments[2] = {managed_string(options.message),
                        managed_string(options.text)};
  if (!open_dialog("JavaScriptPromptDialog", arguments, 2,
                   {{"set_DialogTitle", options.title},
                    {"set_PositiveButtonTitle", options.positive},
                    {"set_NegativeButtonTitle", options.negative}},
                   scene, s_prompt_handle, result))
    return false;
  s_prompt_token = ++s_prompt_next_token;
  if (token)
    *token = s_prompt_token;
  return true;
}

bool PromptPending(uint64_t token) {
  return token != 0 && token == s_prompt_token &&
         Reflect::Target(s_prompt_handle) != nullptr;
}

bool PromptOpen() { return Reflect::Target(s_prompt_handle) != nullptr; }

bool PollPrompt(uint64_t token, bool *confirmed, std::string *text) {
  if (token == 0 || token != s_prompt_token)
    return false;
  MonoObject *dialog = Reflect::Target(s_prompt_handle);
  int32_t button = 0;
  if (!property_value(dialog, "get_Result", &button))
    return false;
  std::string typed;
  MonoObject *body = nullptr;
  if (MonoClassField *body_field = Reflect::FindField(dialog, "body"))
    mono_field_get_value(dialog, body_field, &body);
  for (const char *getter : {"get_InputText", "get_Text"}) {
    if (MonoObject *value = property_object(body, getter)) {
      typed = Mono_to_String(reinterpret_cast<MonoString *>(value));
      break;
    }
  }
  Reflect::Release(s_prompt_handle);
  s_prompt_token = 0;
  if (confirmed)
    *confirmed = button == 0;
  if (text)
    *text = typed;
  return true;
}

}
