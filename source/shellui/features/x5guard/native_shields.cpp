#include "x5guard/native_shields.hpp"

#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/guard.hpp"
#include "x5guard/guard_banner.hpp"

#include <aniketos/detour.h>

#include <cstdint>
#include <string>

namespace X5Guard {
namespace {

namespace Reflect = AniketosUI::Reflect;

std::string s_off;

void ShieldOff(const char *name, const char *why) {
  s_off += (s_off.empty() ? "" : "; ") + std::string(name) + ": " + why;
}

MonoClass *FindClass(MonoImage *image, const char *image_name,
                     const char *space, const char *name) {
  MonoClass *klass = image ? mono_class_from_name(image, space, name) : nullptr;
  Diag::Note(Diag::Kind::Class, (std::string(space) + "." + name).c_str(),
             klass != nullptr,
             klass   ? std::string()
             : image ? std::string("not in ") + image_name
                     : std::string(image_name) + " not loaded");
  return klass;
}

const char *BlockedLink(const std::string &url) {
  if (url.rfind("psaccounts:signin", 0) == 0)
    return "psaccounts:signin";
  if (url.rfind("pssmdlg:", 0) == 0 &&
      url.find("SystemUpdater") != std::string::npos)
    return "SystemUpdaterDialog";
  if (url.rfind("pssettings:", 0) == 0 &&
      (url.find("system_software_update_settings") != std::string::npos ||
       url.find("entry=update") != std::string::npos))
    return "pssettings update";
  return nullptr;
}

void (*s_open_link)(int32_t, MonoString *) = nullptr;

void OpenLinkHook(int32_t user_id, MonoString *url) {
  if (Enabled(Shield::PsnBlocker)) {
    if (const char *what = BlockedLink(Mono_to_String(url))) {
      Report(Shield::PsnBlocker, "native.errordialog", what);
      return;
    }
  }
  s_open_link(user_id, url);
}

void (*s_show_update_dialog)(MonoObject *) = nullptr;

void ShowUpdateDialogHook(MonoObject *page) {
  if (Enabled(Shield::PsnBlocker)) {
    Report(Shield::PsnBlocker, "native.nettest",
           "PageInternetConnectionTest.ShowSystemUpdateDialog");
    return;
  }
  s_show_update_dialog(page);
}

void (*s_launch_signup)(int32_t, MonoObject *, MonoObject *) = nullptr;
int32_t s_user_canceled = 0;

void LaunchSignupHook(int32_t user_id, MonoObject *on_finished,
                      MonoObject *parent_scene) {
  if (!Enabled(Shield::PsnBlocker)) {
    s_launch_signup(user_id, on_finished, parent_scene);
    return;
  }
  Report(Shield::PsnBlocker, "native.signup", "SignupUtility.LaunchSignup");
  void *args[1] = {&s_user_canceled};
  (void)(on_finished && !Reflect::Call(on_finished, "Invoke", 1, args));
}

template <typename Fn>
bool Hook(const char *name, MonoImage *image, MonoClass *klass,
          const char *method, int argc, Fn detour, Fn *original) {
  const uint64_t address =
      klass ? Get_Address_of_Method(image, klass, method, argc) : 0;
  const bool ok = address != 0 &&
                  InstallDetour(address, reinterpret_cast<void *>(detour),
                                reinterpret_cast<void **>(original));
  if (ok) {
    Diag::Note(Diag::Kind::Method, name, true);
    return true;
  }
  const char *const why = !klass    ? "class not found"
                          : !address ? "class found, method not found"
                                     : "method found, detour not installed";
  Diag::Note(Diag::Kind::Method, name, false, why);
  *original = nullptr;
  ShieldOff(name, why);
  return false;
}

}

void InstallNativeShields() {
  if (s_open_link || s_show_update_dialog || s_launch_signup)
    return;
  Diag::Scope scope("NativeShields");
  s_off.clear();
  PrepareBanner();
  MonoImage *uilib = getDLLimage("Sce.Vsh.UILib.dll");
  MonoImage *legacy = getDLLimage("Sce.Vsh.ShellUI.Legacy.dll");

  (void)Hook("Sce.Vsh.ErrorDialog.PropertyGenerator.OpenLink/2", uilib,
             FindClass(uilib, "Sce.Vsh.UILib.dll", "Sce.Vsh.ErrorDialog",
                       "PropertyGenerator"),
             "OpenLink", 2, &OpenLinkHook, &s_open_link);

  (void)Hook(
      "Sce.Vsh.ShellUI.Settings.NetworkUI3.PageInternetConnectionTest."
      "ShowSystemUpdateDialog/0",
      legacy,
      FindClass(legacy, "Sce.Vsh.ShellUI.Legacy.dll",
                "Sce.Vsh.ShellUI.Settings.NetworkUI3",
                "PageInternetConnectionTest"),
      "ShowSystemUpdateDialog", 0, &ShowUpdateDialogHook,
      &s_show_update_dialog);

  MonoClass *login =
      FindClass(legacy, "Sce.Vsh.ShellUI.Legacy.dll", "Sce.Vsh.ShellUI",
                "LoginMgrUtil");
  MonoClass *job = Reflect::NestedClass(login, "CheckSigninStateJob");
  MonoClass *result = Reflect::NestedClass(job, "SignupResult");
  const bool canceled =
      Reflect::EnumValue(result, "UserCanceled", &s_user_canceled);
  Diag::Note(Diag::Kind::Enum,
             "Sce.Vsh.ShellUI.LoginMgrUtil.CheckSigninStateJob.SignupResult."
             "UserCanceled",
             canceled,
             canceled ? ""
             : !login ? "LoginMgrUtil not found"
             : !job   ? "LoginMgrUtil found, nested CheckSigninStateJob not"
             : !result
                 ? "CheckSigninStateJob found, nested SignupResult not"
                 : "SignupResult found, member UserCanceled not");
  if (!canceled) {
    ShieldOff("SignupUtility.LaunchSignup",
              "no SignupResult.UserCanceled to answer the caller with");
  } else {
    (void)Hook("Sce.Vsh.ShellUI.LoginMgrUtil.SignupUtility.LaunchSignup/3",
               legacy, Reflect::NestedClass(login, "SignupUtility"),
               "LaunchSignup", 3, &LaunchSignupHook, &s_launch_signup);
  }

  if (!s_off.empty())
    Diag::FeatureOff("NativeShields", s_off);
}

}
