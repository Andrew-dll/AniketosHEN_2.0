/* Adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/shellui/native-worker.inc), Copyright (C) stupiditytries,
 * GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/mono_symbols.hpp"

#include <cstdint>
#include <initializer_list>

namespace AniketosUI::Kit {

MonoMethod *Exact(MonoClass *klass, const char *name,
                  std::initializer_list<const char *> parameters);
bool Try(MonoMethod *method, void *object, void **args,
         MonoObject **out = nullptr);

class ManagedText {
public:
  explicit ManagedText(const char *text);
  ~ManagedText();
  ManagedText(const ManagedText &) = delete;
  ManagedText &operator=(const ManagedText &) = delete;
  MonoObject *Get() const;

private:
  uint32_t pin_ = 0;
};

}
