/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include "toolbox_route.hpp"

#include <cstdint>
#include <memory>

namespace toolbox {

enum class ProgressOutcome {
  Ongoing,
  Success,
  Failed
};

class IPageStackNavigator {
public:
  virtual ~IPageStackNavigator() = default;
  virtual bool is_under_transition() const = 0;
  virtual bool pop() = 0;
  virtual Page current_active_page() const = 0;
  virtual uint64_t now_ms() const;
};

class DefaultPageStackNavigator : public IPageStackNavigator {
public:
  bool is_under_transition() const override;
  bool pop() override;
  Page current_active_page() const override;
};

struct AutoReturnConfig {
  Page target_page = Page::None;
  uint64_t success_dwell_ms = 800;
  uint64_t error_dwell_ms = 2000;
};

class ProgressAutoReturn {
public:
  explicit ProgressAutoReturn(
      AutoReturnConfig config = {},
      std::shared_ptr<IPageStackNavigator> navigator = nullptr);

  void reset();
  bool poll(ProgressOutcome outcome, uint64_t now_monotonic_ms = 0);
  bool has_triggered() const { return triggered_; }
  uint64_t completed_time_ms() const { return completed_time_ms_; }
  const AutoReturnConfig &config() const { return config_; }

private:
  AutoReturnConfig config_;
  std::shared_ptr<IPageStackNavigator> navigator_;
  uint64_t completed_time_ms_ = 0;
  bool triggered_ = false;
};

}
