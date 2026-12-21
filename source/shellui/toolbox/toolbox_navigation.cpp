/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "toolbox_navigation.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "monodef.h"
#include "x5guard/diag.hpp"

namespace {

constexpr const char *kLegacyCoreNamespace = "Sce.Vsh.ShellUI.Settings.CoreUI3";

MonoDomain *current_domain() {
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  return domain ? domain : Root_Domain;
}

struct UiManager {
  MonoObject *instance = nullptr;
  MonoMethod *push = nullptr;
  MonoMethod *pop = nullptr;
  MonoMethod *get_page_stack = nullptr;
  MonoClass *stack_class = nullptr;
  MonoMethod *get_under_transition = nullptr;
};

UiManager resolve_manager() {
  UiManager manager;
  if (!mono_class_from_name || !mono_class_get_method_from_name ||
      !mono_runtime_invoke)
    return manager;

  MonoImage *legacy_image = getDLLimage(legacy_dec.c_str());
  if (!legacy_image)
    return manager;

  MonoClass *manager_class =
      mono_class_from_name(legacy_image, kLegacyCoreNamespace, "UIManager");
  if (!manager_class)
    return manager;

  MonoMethod *get_instance =
      mono_class_get_method_from_name(manager_class, "get_Instance", 0);
  if (!get_instance)
    return manager;

  MonoObject *exc = nullptr;
  manager.instance = mono_runtime_invoke(get_instance, nullptr, nullptr, &exc);
  if (exc || !manager.instance)
    return {};

  manager.push = mono_class_get_method_from_name(manager_class, "Push", 3);
  manager.pop = mono_class_get_method_from_name(manager_class, "Pop", 1);
  manager.get_page_stack =
      mono_class_get_method_from_name(manager_class, "get_PageStack", 0);

  manager.stack_class = mono_class_from_name(legacy_image, kLegacyCoreNamespace,
                                             "SettingPageStack");
  if (manager.stack_class) {
    manager.get_under_transition = mono_class_get_method_from_name(
        manager.stack_class, "get_UnderTransition", 0);
  }

  return manager;
}

}

bool toolbox_push_resource(const char *resource) {
  if (!resource || !resource[0] || !mono_string_new)
    return false;

  const UiManager manager = resolve_manager();
  MonoDomain *domain = current_domain();
  MonoString *xml = domain ? mono_string_new(domain, resource) : nullptr;
  if (!manager.instance || !manager.push || !xml) {
    const char *detail =
        !manager.instance ? "UIManager.Instance not resolved"
        : !manager.push   ? "Push/3 missing"
                          : "no domain for the resource string";
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, "Legacy UIManager.Push/3",
                        false, detail, "Toolbox");
    return false;
  }

  int animation = 0;
  void *args[] = {xml, nullptr, &animation};
  MonoObject *exc = nullptr;
  mono_runtime_invoke(manager.push, manager.instance, args, &exc);
  return exc == nullptr;
}

bool toolbox_pop_page(void) {
  const UiManager manager = resolve_manager();
  if (!manager.instance || !manager.pop) {
    const char *detail = manager.instance ? "Pop/1 missing"
                                          : "UIManager.Instance not resolved";
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, "Legacy UIManager.Pop/1",
                        false, detail, "Toolbox");
    return false;
  }

  int animation = 0;
  void *args[] = {&animation};
  MonoObject *exc = nullptr;
  mono_runtime_invoke(manager.pop, manager.instance, args, &exc);
  return exc == nullptr;
}

bool toolbox_is_stack_under_transition(void) {
  const UiManager manager = resolve_manager();
  if (!manager.instance || !manager.get_page_stack ||
      !manager.get_under_transition || !mono_object_unbox)
    return false;

  MonoObject *exc = nullptr;
  MonoObject *stack = mono_runtime_invoke(
      manager.get_page_stack, manager.instance, nullptr, &exc);
  if (exc || !stack)
    return false;

  MonoObject *boxed = mono_runtime_invoke(
      manager.get_under_transition, stack, nullptr, &exc);
  if (exc || !boxed)
    return false;

  void *value = mono_object_unbox(boxed);
  return value && *static_cast<bool *>(value);
}
