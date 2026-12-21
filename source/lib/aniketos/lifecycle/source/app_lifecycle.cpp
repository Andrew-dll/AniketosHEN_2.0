/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/app_lifecycle.hpp>

#include <algorithm>
#include <utility>

namespace aniketos::lifecycle {

void RuntimeStartupGate::reset() noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  status_ = RuntimeStartupStatus::Pending;
}

void RuntimeStartupGate::signal(RuntimeStartupStatus status) noexcept {
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ == RuntimeStartupStatus::Pending &&
        status != RuntimeStartupStatus::Pending) {
      status_ = status;
      changed = true;
    }
  }
  if (changed)
    ready_.notify_all();
}

RuntimeStartupStatus RuntimeStartupGate::wait_for(
    std::chrono::milliseconds timeout) noexcept {
  bool timed_out = false;
  RuntimeStartupStatus status = RuntimeStartupStatus::Pending;
  {
    std::unique_lock<std::mutex> lock(mutex_);
    ready_.wait_for(lock, timeout, [this] {
      return status_ != RuntimeStartupStatus::Pending;
    });
    if (status_ == RuntimeStartupStatus::Pending) {
      status_ = RuntimeStartupStatus::Timeout;
      timed_out = true;
    }
    status = status_;
  }
  if (timed_out)
    ready_.notify_all();
  return status;
}

RuntimeStartupStatus RuntimeStartupGate::status() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

Dispatcher::Dispatcher(size_t max_pending) noexcept
    : max_pending_(max_pending == 0 ? 1 : max_pending) {}

Dispatcher::~Dispatcher() { stop(); }

bool Dispatcher::subscribe(ISubscriber &subscriber) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  if (started_)
    return false;
  if (std::find(subscribers_.begin(), subscribers_.end(), &subscriber) !=
      subscribers_.end())
    return false;
  subscribers_.push_back(&subscriber);
  std::stable_sort(subscribers_.begin(), subscribers_.end(),
                   [](const ISubscriber *left, const ISubscriber *right) {
                     return left->priority() < right->priority();
                   });
  return true;
}

bool Dispatcher::start() noexcept {
  std::unique_lock<std::mutex> lock(mutex_);
  if (started_) {
    if (!stopping_)
      return true;
    ready_.wait(lock, [this] { return !started_; });
  }
  if (pthread_create(&worker_, nullptr, worker_entry, this) != 0)
    return false;
  stopping_ = false;
  started_ = true;
  return true;
}

void Dispatcher::stop() noexcept {
  pthread_t worker{};
  {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!started_)
      return;
    if (stopping_) {
      ready_.wait(lock, [this] { return !started_; });
      return;
    }
    stopping_ = true;
    pending_.clear();
    worker = worker_;
  }
  ready_.notify_all();
  (void)pthread_join(worker, nullptr);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    started_ = false;
  }
  ready_.notify_all();
}

bool Dispatcher::publish(Event event) noexcept {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_ || stopping_ || event.app.pid <= 1 ||
        event.app.title_id.empty() || pending_.size() >= max_pending_)
      return false;
    event.sequence = next_sequence_++;
    pending_.push_back(std::move(event));
  }
  ready_.notify_one();
  return true;
}

void *Dispatcher::worker_entry(void *context) noexcept {
  static_cast<Dispatcher *>(context)->run();
  return nullptr;
}

void Dispatcher::run() noexcept {
  std::vector<ISubscriber *> subscribers;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    subscribers = subscribers_;
  }
  for (;;) {
    Event event;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      ready_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
      if (stopping_)
        return;
      event = std::move(pending_.front());
      pending_.pop_front();
    }
    for (ISubscriber *subscriber : subscribers) {
      if (!subscriber->on_event(event))
        break;
    }
  }
}

}
