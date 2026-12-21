/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"

#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_shell/rn_scripts/script_injector.hpp"
#include "aniketos_ui/diag_lookup.hpp"
#include "external_symbols.hpp"
#include "x5guard/diag.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

namespace {

std::atomic<bool> g_home_reload_pending{false};

}

MonoImage *getDLLimage(const char *dll_file) {
  namespace Diag = X5Guard::Diag;
  namespace Lookup = AniketosUI::DiagLookup;
  if (!dll_file)
    return nullptr;
  const std::string dll_path =
      "/system_ex/common_ex/lib/" + std::string(dll_file);
  MonoAssembly *assembly =
      mono_domain_assembly_open(Root_Domain, dll_path.c_str());
  if (!assembly) {
    if (Lookup::First(nullptr, dll_file, 0, Lookup::kMiss))
      Diag::Note(Diag::Kind::Image, dll_file, false,
                 "mono_domain_assembly_open failed for " + dll_path);
    return nullptr;
  }

  MonoImage *image = mono_assembly_get_image(assembly);
  if (!image) {
    if (Lookup::First(nullptr, dll_file, 1, Lookup::kMiss))
      Diag::Note(Diag::Kind::Image, dll_file, false,
                 "assembly opened, mono_assembly_get_image returned null");
    return nullptr;
  }
  if (Lookup::First(nullptr, dll_file, 0, Lookup::kHit))
    Diag::Note(Diag::Kind::Image, dll_file, true);
  return image;
}

MonoObject *New_Object(MonoClass *klass) {
  if (!klass || !mono_object_new || !Root_Domain)
    return nullptr;
  return mono_object_new(Root_Domain, klass);
}

MonoObject *CreateUIColor(float r, float g, float b, float a) {
  if (!pui_img)
    return nullptr;
  MonoClass *color_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI", "UIColor");
  if (!color_class)
    return nullptr;
  MonoObject *instance = New_Object(color_class);
  if (!instance || !mono_object_unbox)
    return nullptr;
  void *unboxed = mono_object_unbox(instance);
  if (!unboxed)
    return nullptr;
  MonoObject *payload = static_cast<MonoObject *>(unboxed);
  Invoke<void>(pui_img, color_class, payload, ".ctor", r, g, b, a);
  return payload;
}

MonoObject *CreateUIFont(int size, int style, int weight) {
  if (!pui_img)
    return nullptr;
  MonoClass *font_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "UIFont");
  if (!font_class)
    return nullptr;
  MonoObject *instance = New_Object(font_class);
  if (!instance || !mono_object_unbox)
    return nullptr;
  void *unboxed = mono_object_unbox(instance);
  if (!unboxed)
    return nullptr;
  MonoObject *payload = static_cast<MonoObject *>(unboxed);
  Invoke<void>(pui_img, font_class, payload, ".ctor", size, style, weight);
  return payload;
}

MonoObject *CreateLabel(const char *name, float x, float y, const char *text,
                        MonoObject *font, int horz_align, int vert_align,
                        float r, float g, float b, float a) {
  if (!pui_img || !name || !text || !mono_string_new || !Root_Domain)
    return nullptr;
  MonoClass *label_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Label");
  if (!label_class)
    return nullptr;
  MonoObject *label = New_Object(label_class);
  if (!label || !mono_runtime_object_init)
    return nullptr;
  mono_runtime_object_init(label);

  MonoString *managed_name = mono_string_new(Root_Domain, name);
  MonoString *managed_text = mono_string_new(Root_Domain, text);
  if (!managed_name || !managed_text)
    return nullptr;
  Set_Property(label_class, label, "Name", managed_name);
  Set_Property(label_class, label, "Text", managed_text);
  Set_Property_Invoke(label_class, label, "Font", font);
  Set_Property(label_class, label, "HorizontalAlignment", horz_align);
  Set_Property(label_class, label, "VerticalAlignment", vert_align);
  Set_Property_Invoke(label_class, label, "TextColor",
                      CreateUIColor(r, g, b, a));
  Set_Property(label_class, label, "FitWidthToText", false);
  Set_Property(label_class, label, "FitHeightToText", true);
  Set_Property(label_class, label, "MaxLineCount", 1);
  return label;
}

void Widget_Append_Child(MonoObject *widget, MonoObject *child) {
  if (!pui_img || !widget || !child || !mono_runtime_invoke)
    return;
  MonoClass *widget_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Widget");
  if (!widget_class)
    return;
  MonoMethod *append_child =
      mono_class_get_method_from_name(widget_class, "AppendChild", 1);
  if (!append_child)
    return;
  void *args[] = {child};
  mono_runtime_invoke(append_child, widget, args, nullptr);
}

namespace {

uint64_t note_method(MonoImage *image, MonoClass *klass, const char *space,
                     const char *class_name, const char *method_name,
                     int argc, MonoMethod *method, uint64_t address) {
  namespace Diag = X5Guard::Diag;
  namespace Lookup = AniketosUI::DiagLookup;
  const bool ok = address != 0;
  const void *owner = klass ? static_cast<const void *>(klass)
                            : static_cast<const void *>(image);
  if (!Lookup::First(owner, method_name, argc,
                     ok ? Lookup::kHit : Lookup::kMiss,
                     klass ? nullptr : class_name))
    return address;
  const std::string klass_name =
      class_name
          ? (space && *space ? std::string(space) + "." : std::string()) +
                class_name
          : Lookup::ClassName(klass);
  const std::string what = Lookup::What(klass_name, method_name, argc);
  if (ok) {
    Diag::Note(Diag::Kind::Method, what.c_str(), true);
    return address;
  }
  std::string detail = "image " + Lookup::ImageName(image) + ": ";
  if (!klass) {
    detail += image ? "class not found" : "image null";
  } else if (!method) {
    const std::string argcs = Lookup::ArgcsOf(klass, method_name, false);
    detail += argcs.empty()
                  ? "class found, no method of that name"
                  : "class found, method has argc " + argcs + " only (wanted " +
                        std::to_string(argc) + ")";
  } else {
    detail += "method found, mono_compile_method returned 0";
  }
  Diag::Note(Diag::Kind::Method, what.c_str(), false, detail);
  return 0;
}

}

uint64_t Get_Address_of_Method(MonoImage *assembly_image,
                               const char *name_space, const char *class_name,
                               const char *method_name, int param_count) {
  if (!class_name || !method_name || !mono_class_from_name ||
      !mono_class_get_method_from_name || !mono_compile_method)
    return 0;
  if (!assembly_image)
    return note_method(nullptr, nullptr, name_space, class_name, method_name,
                       param_count, nullptr, 0);
  MonoClass *klass =
      mono_class_from_name(assembly_image, name_space, class_name);
  MonoMethod *method =
      klass ? mono_class_get_method_from_name(klass, method_name, param_count)
            : nullptr;
  return note_method(assembly_image, klass, name_space, class_name, method_name,
                     param_count, method,
                     method ? mono_compile_method(method) : 0);
}

uint64_t Get_Address_of_Method(MonoImage *assembly_image, MonoClass *klass,
                               const char *method_name, int param_count) {
  if (!klass || !method_name || !mono_class_get_method_from_name ||
      !mono_compile_method)
    return 0;
  MonoMethod *method =
      mono_class_get_method_from_name(klass, method_name, param_count);
  return note_method(assembly_image, klass, nullptr, nullptr, method_name,
                     param_count, method,
                     method ? mono_compile_method(method) : 0);
}

MonoObject *Get_Instance(MonoClass *klass, const char *instance_name) {
  namespace Lookup = AniketosUI::DiagLookup;
  if (!klass || !instance_name || !mono_class_get_property_from_name ||
      !mono_property_get_get_method || !mono_runtime_invoke)
    return nullptr;

  MonoProperty *property =
      mono_class_get_property_from_name(klass, instance_name);
  MonoMethod *getter =
      property ? mono_property_get_get_method(property) : nullptr;
  const bool found = getter != nullptr;
  if (Lookup::First(klass, instance_name, -1,
                    found ? Lookup::kHit : Lookup::kMiss))
    X5Guard::Diag::Note(
        X5Guard::Diag::Kind::Field,
        Lookup::What(Lookup::ClassName(klass), instance_name, -1).c_str(),
        found,
        found ? std::string()
              : property ? "property found, no getter"
                         : "no property of that name");
  if (!getter)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *instance =
      mono_runtime_invoke(getter, nullptr, nullptr, &exception);
  return exception ? nullptr : instance;
}

std::string Mono_to_String(MonoString *str) {
  if (!str || !mono_string_to_utf8)
    return {};
  const char *utf8 = mono_string_to_utf8(str);
  if (!utf8)
    return {};
  std::string result(utf8);
  if (mono_free)
    mono_free(const_cast<char *>(utf8));
  return result;
}

std::string GetPropertyValue(MonoObject *element, const char *property_name) {
  if (!element || !element->vtable || !property_name ||
      !mono_class_get_property_from_name || !mono_property_get_get_method ||
      !mono_runtime_invoke)
    return {};
  MonoClass *element_class = element->vtable->klass;
  if (!element_class)
    return {};
  MonoProperty *property =
      mono_class_get_property_from_name(element_class, property_name);
  if (!property)
    return {};
  MonoMethod *getter = mono_property_get_get_method(property);
  if (!getter)
    return {};
  MonoObject *exception = nullptr;
  MonoObject *result =
      mono_runtime_invoke(getter, element, nullptr, &exception);
  if (exception || !result)
    return {};
  return Mono_to_String(reinterpret_cast<MonoString *>(result));
}

MonoObject *InvokeByDesc(MonoClass *klass, const char *method_desc,
                         void *instance, void *args) {
  if (!klass || !method_desc || !mono_method_desc_new ||
      !mono_method_desc_search_in_class || !mono_method_desc_free ||
      !mono_runtime_invoke)
    return nullptr;
  MonoMethodDesc *desc = mono_method_desc_new(method_desc, 1);
  if (!desc)
    return nullptr;
  MonoMethod *method = mono_method_desc_search_in_class(desc, klass);
  mono_method_desc_free(desc);
  if (!method) {
    namespace Lookup = AniketosUI::DiagLookup;
    if (Lookup::First(klass, method_desc, -1, Lookup::kMiss))
      X5Guard::Diag::Note(
          X5Guard::Diag::Kind::Method,
          (Lookup::ClassName(klass) + method_desc).c_str(), false,
          "mono_method_desc_search_in_class found nothing");
    return nullptr;
  }
  MonoObject *exception = nullptr;
  MonoObject *result = mono_runtime_invoke(
      method, instance, static_cast<void **>(args), &exception);
  return exception ? nullptr : result;
}

namespace {

std::mutex g_xml_stream_lock;
constexpr size_t kXmlStreamSlots = 4;
uint32_t g_xml_stream_handles[kXmlStreamSlots] = {};
size_t g_xml_stream_cursor = 0;

uint32_t root_xml_stream(MonoObject *stream) {
  if (!stream || !mono_gchandle_new)
    return 0;
  std::lock_guard<std::mutex> lock(g_xml_stream_lock);
  uint32_t &slot = g_xml_stream_handles[g_xml_stream_cursor];
  if (slot != 0 && mono_gchandle_free)
    mono_gchandle_free(slot);
  const uint32_t handle = mono_gchandle_new(stream, 1);
  slot = handle;
  g_xml_stream_cursor = (g_xml_stream_cursor + 1) % kXmlStreamSlots;
  return handle;
}

}

MonoObject *New_Mono_XML_From_String(std::string xml_doc,
                                     MonoDomain *domain) {
  if (!domain)
    domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  if (xml_doc.empty() || !domain || !MemoryStream_IO || !mono_array_new ||
      !mono_get_byte_class || !mono_array_addr_with_size ||
      !mono_object_new)
    return nullptr;

  MonoArray *bytes =
      mono_array_new(domain, mono_get_byte_class(), xml_doc.size());
  if (!bytes)
    return nullptr;
  char *data = mono_array_addr_with_size(bytes, sizeof(char), 0);
  if (!data)
    return nullptr;
  std::memcpy(data, xml_doc.data(), xml_doc.size());

  MonoObject *stream = mono_object_new(domain, MemoryStream_IO);
  if (!stream)
    return nullptr;
  void *args[] = {bytes};
  InvokeByDesc(MemoryStream_IO, ":.ctor(byte[])", stream, args);
  root_xml_stream(stream);
  return stream;
}

bool SetVersionString(const char *str) {
  if (!str)
    return false;
  MonoAssembly *assembly =
      mono_domain_assembly_open(Root_Domain, uilib_dll.c_str());
  const bool opened = assembly != nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Image, uilib_dll.c_str(), opened,
                      "mono_domain_assembly_open failed");
  if (!opened)
    return false;

  MonoImage *image = mono_assembly_get_image(assembly);
  MonoClass *info_class =
      image ? mono_class_from_name(image, uilib.c_str(), Sysinfo.c_str())
            : nullptr;
  const bool found_class = info_class != nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      (uilib + "." + Sysinfo).c_str(), found_class,
                      "not in " + uilib_dll);
  if (!found_class)
    return false;

  MonoObject *instance = Get_Instance(info_class, "Instance");
  if (!instance)
    return false;

  MonoMethod *set_version =
      mono_class_get_method_from_name(info_class, display_info.c_str(), 1);
  const bool found_method = set_version != nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                      (Sysinfo + "." + display_info + "/1").c_str(),
                      found_method, "class found, no such setter");
  if (!found_method)
    return false;

  if (!mono_string_new)
    return false;
  MonoString *managed = mono_string_new(Root_Domain, str);
  if (!managed)
    return false;
  void *args[] = {managed};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(set_version, instance, args, &exception);
  return exception == nullptr;
}

void ReloadRNPSApp(const char *title_id) {
  using ReloadAppFn = void (*)(MonoString *);
  if (!title_id || !mono_string_new || !Root_Domain)
    return;
  ReloadAppFn reload_app = reinterpret_cast<ReloadAppFn>(
      Get_Address_of_Method(react_common_img, "ReactNative.Vsh.Common",
                            "ReactApplicationSceneManager", "ReloadApp", 1));
  if (!reload_app)
    return;
  MonoString *managed = mono_string_new(Root_Domain, title_id);
  if (!managed)
    return;
  ScriptInjector::NoteRequestedReload(title_id);
  reload_app(managed);
}

void shellui_request_home_reload(void) {
  if (g_home_reload_pending.exchange(true, std::memory_order_acq_rel))
    return;
}

void shellui_poll_home_reload(void) {
  if (shellui_home_reload_held(g_home_reload_pending))
    return;
  if (!g_home_reload_pending.exchange(false, std::memory_order_acq_rel))
    return;
  ReloadRNPSApp("NPXS40002");
  shellui_mark_home_reload_applied();
}
