#pragma once

#include <string>

namespace X5Guard::Diag {

enum class Kind {
  Image,
  Class,
  Method,
  Field,
  Enum,
  Detour,
  Symbol,
  Pattern,
  Script,
  File,
  Other,
};

class Scope {
public:
  explicit Scope(const char *component);
  ~Scope();
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;

private:
  const char *previous_;
};

class Probe {
public:
  Probe();
  ~Probe();
  Probe(const Probe &) = delete;
  Probe &operator=(const Probe &) = delete;
};

const char *Component();

bool Note(Kind kind, const char *what, bool ok,
          const std::string &detail = std::string(),
          const char *component = nullptr);

void FeatureOff(const char *component, const std::string &reason);
std::string WriteReport();
unsigned Hits();
unsigned Misses();
std::string MissingComponents();

}
