#pragma once

#include <cstdint>
#include <string>

#include "external_symbols.hpp"

namespace SystemDialogs {

enum class AlertStyle { FullScreen, HalfScreen, Popup, TransparentPopup };

struct AlertOptions {
  AlertStyle style = AlertStyle::Popup;
  std::string title;
  std::string message;
  std::string positive;
  std::string negative;
  std::string neutral;
  std::string second_neutral;
  std::string check_box;
};

bool ShowAlert(const AlertOptions &options, std::string *failure = nullptr,
               MonoObject *scene = nullptr);
bool PollAlert(int *result);
bool AlertPending();
uint64_t AlertSerial();

struct PromptOptions {
  std::string title;
  std::string message;
  std::string text;
  std::string positive;
  std::string negative;
};

bool ShowPrompt(const PromptOptions &options, std::string *failure = nullptr,
                MonoObject *scene = nullptr, uint64_t *token = nullptr);
bool PollPrompt(uint64_t token, bool *confirmed, std::string *text);
bool PromptPending(uint64_t token);
bool PromptOpen();

MonoObject *FocusedScene();

}
