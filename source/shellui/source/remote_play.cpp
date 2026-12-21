/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "account_activator.h"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "ps5_settings_ui.hpp"
#include "remote_play.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/notify.h>

#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <sstream>
#include <string>

namespace {

constexpr int kRemotePlayEnableRegistry = 0x41810000;
constexpr size_t kBase64OutputSize = 13;
constexpr char kBase64Table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::atomic<remote_play::PairingState> pairing_state{
    remote_play::PairingState::Idle};
bool confirm_thread_created = false;
pthread_t confirm_thread{};
MonoObject *remote_play_page = nullptr;
uint32_t remote_play_page_handle = 0;

void release_remote_play_page() {
  if (remote_play_page_handle && mono_gchandle_free)
    mono_gchandle_free(remote_play_page_handle);
  remote_play_page = nullptr;
  remote_play_page_handle = 0;
}

void invalidate_pin_registration() {
  if (sceRemoteplayNotifyPinCodeError)
    (void)sceRemoteplayNotifyPinCodeError(1);
}

void base64_encode(uint64_t input, char *output, size_t output_size) {
  if (!output || output_size < kBase64OutputSize)
    return;

  unsigned char bytes[8]{};
  for (int i = 0; i < 8; ++i)
    bytes[i] = static_cast<unsigned char>((input >> (i * 8)) & 0xff);

  size_t out = 0;
  for (int i = 0; i < 8;) {
    const uint32_t first = bytes[i++];
    const uint32_t second = i < 8 ? bytes[i++] : 0;
    const uint32_t third = i < 8 ? bytes[i++] : 0;
    const uint32_t triple = (first << 16) | (second << 8) | third;
    output[out++] = kBase64Table[(triple >> 18) & 0x3f];
    output[out++] = kBase64Table[(triple >> 12) & 0x3f];
    output[out++] = kBase64Table[(triple >> 6) & 0x3f];
    output[out++] = kBase64Table[triple & 0x3f];
  }
  output[11] = '=';
  output[12] = '\0';
}

void *confirm_registration_loop(void *) {
  int pair_status = -1;
  int pair_error = -1;

  while (pairing_state.load(std::memory_order_acquire) ==
         remote_play::PairingState::Waiting) {
    if (!sceRemoteplayConfirmDeviceRegist) {
      if (remote_play::try_finish_pairing(
              pairing_state, remote_play::PairingState::Failed)) {
        aniketos_notify_debug("notify.remote_play.unavailable");
        invalidate_pin_registration();
      }
      break;
    }

    const int error = sceRemoteplayConfirmDeviceRegist(&pair_status, &pair_error);
    if (error) {
      if (remote_play::try_finish_pairing(
              pairing_state, remote_play::PairingState::Failed)) {
        aniketos_notify_debug("notify.remote_play.pairing_failed_fmt", error);
        invalidate_pin_registration();
      }
      break;
    }
    if (pair_status == 2) {
      if (remote_play::try_finish_pairing(
              pairing_state, remote_play::PairingState::Paired)) {
        aniketos_notify_debug("notify.remote_play.paired");
        invalidate_pin_registration();
      }
      break;
    }
    if (pair_status == 3 || pair_status == 4) {
      if (remote_play::try_finish_pairing(
              pairing_state, remote_play::PairingState::Failed)) {
        aniketos_notify_debug("notify.remote_play.pairing_failed_fmt",
                              pair_error);
        invalidate_pin_registration();
      }
      break;
    }
  }

  return nullptr;
}

void join_confirm_registration_thread() {
  if (confirm_thread_created) {
    pthread_join(confirm_thread, nullptr);
    confirm_thread_created = false;
  }
}

bool generate_pin_code(uint32_t *pin_out) {
  if (!pin_out)
    return false;
  if (!sceRemoteplayNotifyPinCodeError || !sceRemoteplayGeneratePinCode) {
    pairing_state.store(remote_play::PairingState::Failed,
                        std::memory_order_release);
    aniketos_notify_debug("notify.remote_play.unavailable");
    return false;
  }

  (void)remote_play::try_finish_pairing(
      pairing_state, remote_play::PairingState::Cancelled);
  invalidate_pin_registration();
  join_confirm_registration_thread();

  uint32_t pin = 0;
  const int generate_error = sceRemoteplayGeneratePinCode(&pin);
  if (generate_error != 0) {
    pairing_state.store(remote_play::PairingState::Failed,
                        std::memory_order_release);
    aniketos_notify_debug("notify.remote_play.pairing_failed_fmt",
                          generate_error);
    invalidate_pin_registration();
    return false;
  }

  pairing_state.store(remote_play::PairingState::Waiting,
                      std::memory_order_release);
  if (pthread_create(&confirm_thread, nullptr, confirm_registration_loop,
                     nullptr) != 0) {
    pairing_state.store(remote_play::PairingState::Failed,
                        std::memory_order_release);
    aniketos_notify_debug("notify.remote_play.pairing_start_failed");
    invalidate_pin_registration();
    return false;
  }
  confirm_thread_created = true;
  *pin_out = pin;
  aniketos_notify_debug("notify.remote_play.waiting");
  return true;
}

bool initialize_remote_play() {
  if (!sceRemoteplayInitialize) {
    aniketos_notify_debug("notify.remote_play.unavailable");
    return false;
  }

  int enabled = 0;
  const int read_error = sceRegMgrGetInt_hook(kRemotePlayEnableRegistry, &enabled);
  if (read_error != 0) {
    aniketos_notify_debug("notify.remote_play.read_failed_fmt", read_error);
  } else if (enabled != 1) {
    const int write_error = sceRegMgrSetInt(kRemotePlayEnableRegistry, 1);
    if (write_error != 0)
      aniketos_notify_debug("notify.remote_play.enable_failed_fmt", write_error);
  }

  (void)sceRemoteplayInitialize(nullptr, 0);
  return true;
}

}

std::string g_remote_play_info;

void remote_play_bind_page(MonoObject *page) {
  if (!page || page == remote_play_page)
    return;

  release_remote_play_page();
  if (!mono_gchandle_new)
    return;

  remote_play_page_handle = mono_gchandle_new(page, 1);
  if (!remote_play_page_handle)
    return;

  remote_play_page = page;
}

bool remote_play_handle_popping(MonoObject *outgoing) {
  if (!outgoing || outgoing != remote_play_page)
    return false;

  release_remote_play_page();
  const bool cancelled = remote_play::try_finish_pairing(
      pairing_state, remote_play::PairingState::Cancelled);
  if (cancelled) {
    aniketos_notify_debug("notify.remote_play.pairing_cancelled");
    invalidate_pin_registration();
  }
  join_confirm_registration_thread();
  return true;
}

void generate_remote_play_xml(std::string &xml_buffer) {
  char encoded_account_id[16]{};
  g_remote_play_info.clear();
  ps5ui::Page page("remote_play_pin_display",
                   toolbox_i18n::tr("remote_play.details.title"));
  page.root_style(ps5ui::Style::Center);

  Activator activator(true);
  if (!activator.Valid() || activator.IsNotActivated()) {
    const char *message = !activator.Valid()
                              ? toolbox_i18n::tr("account.error.read")
                              : toolbox_i18n::tr("account.status.not_activated");
    page.label("id_remote_play_account_required", message,
               ps5ui::Style::Center);
    xml_buffer = page.build();
    return;
  }

  static bool initialized = false;
  if (!initialized) {
    if (!initialize_remote_play()) {
      page.label("id_remote_play_pin_error",
                 toolbox_i18n::tr("notify.remote_play.unavailable"),
                 ps5ui::Style::Center);
      xml_buffer = page.build();
      return;
    }
    initialized = true;
  }

  uint32_t pin = 0;
  if (!generate_pin_code(&pin)) {
    page.label("id_remote_play_pin_error",
               toolbox_i18n::tr("notify.remote_play.pairing_start_failed"),
               ps5ui::Style::Center);
    xml_buffer = page.build();
    return;
  }

  const uint64_t account_id = activator.currentUser.accountID;
  base64_encode(account_id, encoded_account_id, sizeof(encoded_account_id));
  const std::string account_text =
      toolbox_i18n::format("remote_play.account_fmt", encoded_account_id);
  const std::string pin_text =
      toolbox_i18n::format("remote_play.pin_fmt", pin / 10000, pin % 10000);
  std::ostringstream decoded_hex;
  decoded_hex << std::uppercase << std::hex << account_id;
  std::string decoded_text =
      toolbox_i18n::tr("remote_play.decoded_account_fmt");
  const size_t decoded_marker = decoded_text.find("%X");
  if (decoded_marker != std::string::npos)
    decoded_text.replace(decoded_marker, 2, decoded_hex.str());
  std::ostringstream details;
  details << account_text << "\n" << decoded_text << "\n" << pin_text;
  g_remote_play_info = details.str();

  page.label("id_remote_play_pin", pin_text, ps5ui::Style::Center)
      .label("id_remote_play_account", account_text, ps5ui::Style::Center);
  if (usbpath() != -1)
    page.button("id_save_rp_info", toolbox_i18n::tr("remote_play.save"),
                std::nullopt, std::nullopt, std::nullopt,
                ps5ui::Style::Center);
  xml_buffer = page.build();
}
