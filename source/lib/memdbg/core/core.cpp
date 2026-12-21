#include "core/core.hpp"

#include <algorithm>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace memdbg {
namespace {

constexpr size_t kPage = 16384;
constexpr uint64_t kAddressMask = (1ull << 48) - 1;
constexpr uint64_t kRunMax = 0xffff;
constexpr unsigned kRunHitsShift = 48;

bool is_float(ValueType type) { return type == ValueType::F32 || type == ValueType::F64; }

bool is_signed(ValueType type) {
  return type == ValueType::I8 || type == ValueType::I16 || type == ValueType::I32 ||
         type == ValueType::I64;
}

template <class T>
T load_value(const uint8_t *bytes) {
  T value;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

template <class T>
bool within_tolerance(T value, T target, double tolerance) {
  if constexpr (std::is_floating_point_v<T>)
    return std::fabs(double(value) - double(target)) <= tolerance;
  else
    return value == target;
}

template <class T>
T wrapped_difference(T to, T from) {
  if constexpr (std::is_floating_point_v<T>) {
    return to - from;
  } else {
    using U = std::make_unsigned_t<T>;
    return T(U(U(to) - U(from)));
  }
}

template <class T>
bool matches_query(const ScanQuery &query, T value, T previous, T a, T b) {
  switch (query.compare) {
  case Compare::Exact: return within_tolerance(value, a, query.tolerance);
  case Compare::Not: return !within_tolerance(value, a, query.tolerance);
  case Compare::Greater: return value > a;
  case Compare::Less: return value < a;
  case Compare::Between: return value >= a && value <= b;
  case Compare::Unknown: return true;
  case Compare::Changed: return std::memcmp(&value, &previous, sizeof(value)) != 0;
  case Compare::Unchanged: return std::memcmp(&value, &previous, sizeof(value)) == 0;
  case Compare::Increased: return value > previous;
  case Compare::Decreased: return value < previous;
  case Compare::IncreasedBy:
    return within_tolerance(wrapped_difference(value, previous), a, query.tolerance);
  case Compare::DecreasedBy:
    return within_tolerance(wrapped_difference(previous, value), a, query.tolerance);
  }
  return false;
}

bool wanted(Want want, bool has) { return want == Want::Any || (want == Want::Yes) == has; }

uint64_t ceil_div(uint64_t value, uint64_t divisor) {
  return value / divisor + (value % divisor != 0 ? 1 : 0);
}

}

std::optional<Compare> parse_compare(std::string_view name) {
  static constexpr std::string_view names[] = {
      "exact", "not", "greater", "less", "between", "unknown", "changed",
      "unchanged", "increased", "decreased", "increased_by", "decreased_by"};
  for (size_t i = 0; i < std::size(names); ++i)
    if (name == names[i]) return static_cast<Compare>(i);
  return std::nullopt;
}

std::optional<ParsedValue> parse_value(ValueType type, std::string_view text) {
  const size_t size = value_size(type);
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  if (!size || text.empty()) return std::nullopt;
  const bool negative = text.front() == '-';
  if (negative || text.front() == '+') text.remove_prefix(1);
  const bool hex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
  if (hex) text.remove_prefix(2);
  const char *const end = text.data() + text.size();
  const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };

  ParsedValue out;
  double real = 0;
  if (hex || !is_float(type)) {
    uint64_t magnitude = 0;
    const auto [stop, error] = std::from_chars(text.data(), end, magnitude, hex ? 16 : 10);
    if (error != std::errc{} || stop != end) return std::nullopt;
    if (!is_float(type)) {
      const unsigned bits = unsigned(size) * 8;
      const uint64_t all = bits == 64 ? ~0ull : (1ull << bits) - 1;
      const uint64_t top = 1ull << (bits - 1);
      const uint64_t limit = negative ? (is_signed(type) ? top : 0)
                                      : (hex || !is_signed(type) ? all : top - 1);
      if (magnitude > limit) return std::nullopt;
      const uint64_t raw = negative ? 0 - magnitude : magnitude;
      std::memcpy(out.bytes.data(), &raw, size);
      return out;
    }
    real = double(magnitude);
    out.rounded_tolerance = 0.5;
  } else {
    size_t at = 0;
    size_t digits = 0;
    int fraction = 0;
    int exponent = 0;
    for (; at < text.size() && is_digit(text[at]); ++at) ++digits;
    if (at < text.size() && text[at] == '.') {
      for (++at; at < text.size() && is_digit(text[at]); ++at) {
        ++digits;
        ++fraction;
      }
    }
    if (!digits) return std::nullopt;
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
      ++at;
      if (at + 1 < text.size() && text[at] == '+' && is_digit(text[at + 1])) ++at;
      const auto [stop, error] = std::from_chars(text.data() + at, end, exponent);
      if (error != std::errc{} || stop != end) return std::nullopt;
      at = text.size();
    }
    if (at != text.size()) return std::nullopt;
    real = std::strtod(std::string(text).c_str(), nullptr);
    const int64_t decimal_places = int64_t(fraction) - exponent;
    out.rounded_tolerance =
        0.5 * std::pow(10.0, -double(std::clamp<int64_t>(decimal_places, 0, 300)));
  }
  if (negative) real = -real;
  if (!std::isfinite(real)) return std::nullopt;
  if (type == ValueType::F32) {
    if (std::fabs(real) > double(FLT_MAX)) return std::nullopt;
    const float narrowed = static_cast<float>(real);
    std::memcpy(out.bytes.data(), &narrowed, sizeof(narrowed));
  } else {
    std::memcpy(out.bytes.data(), &real, sizeof(real));
  }
  return out;
}

std::string format_value(ValueType type, const uint8_t *bytes) {
  const size_t size = value_size(type);
  if (!size) return {};
  char text[40];
  if (is_float(type)) {
    const bool narrow = type == ValueType::F32;
    const double real = narrow ? double(load_value<float>(bytes)) : load_value<double>(bytes);
    const int first_precision = narrow ? 6 : 15;
    const int last_precision = narrow ? 9 : 17;
    for (int precision = first_precision;; ++precision) {
      std::snprintf(text, sizeof(text), "%.*g", precision, real);
      const double parsed =
          narrow ? double(std::strtof(text, nullptr)) : std::strtod(text, nullptr);
      if (precision == last_precision || parsed == real) return text;
    }
  }
  uint64_t raw = 0;
  std::memcpy(&raw, bytes, size);
  const unsigned shift = 64 - unsigned(size) * 8;
  const auto result = is_signed(type)
                          ? std::to_chars(text, text + sizeof(text),
                                          int64_t(raw << shift) >> shift)
                          : std::to_chars(text, text + sizeof(text), raw);
  return std::string(text, result.ptr);
}

Scanner::Store::~Store() {
  if (!file_) return;
  std::fclose(file_);
  std::remove(path_.c_str());
}

bool Scanner::Store::open(const std::string &path) {
  path_ = path;
  file_ = std::fopen(path.c_str(), "w+b");
  if (file_) std::setvbuf(file_, nullptr, _IOFBF, 1u << 20);
  return file_ != nullptr;
}

bool Scanner::Store::append(const uint8_t *data, size_t size) {
  if (file_) return std::fwrite(data, 1, size, file_) == size;
  ram_.insert(ram_.end(), data, data + size);
  return true;
}

bool Scanner::Store::read(uint64_t offset, uint8_t *out, size_t size) {
  if (!size) return true;
  if (file_)
    return fseeko(file_, off_t(offset), SEEK_SET) == 0 &&
           std::fread(out, 1, size, file_) == size;
  if (offset > ram_.size() || size > ram_.size() - offset) return false;
  std::copy_n(ram_.begin() + std::ptrdiff_t(offset), size, out);
  return true;
}

std::unique_ptr<Scanner::Generation> Scanner::make_generation() {
  auto generation = std::make_unique<Generation>();
  if (!limits_.spill_path.empty() &&
      !generation->values.open(limits_.spill_path + "." + std::to_string(serial_++)))
    return nullptr;
  return generation;
}

bool Scanner::emit(Generation &out, Address address, const uint8_t *values, uint64_t hits) {
  const size_t size = value_size(type_);
  while (hits) {
    const uint64_t last_hits = out.runs.empty() ? 0 : out.runs.back() >> kRunHitsShift;
    const bool can_extend = last_hits != 0 && last_hits < kRunMax && out.next == address;
    uint64_t take = std::min({hits, can_extend ? kRunMax - last_hits : kRunMax,
                              limits_.max_hits - out.count});
    const uint64_t ram_needed = out.runs.size() * sizeof(uint64_t) + out.values.ram_bytes() +
                                (can_extend ? 0 : sizeof(uint64_t));
    if (ram_needed > limits_.max_ram_bytes)
      take = 0;
    else if (!out.values.on_file())
      take = std::min(take, (limits_.max_ram_bytes - ram_needed) / size);
    if (!take || !out.values.append(values, take * size)) {
      out.truncated = true;
      return false;
    }
    if (can_extend)
      out.runs.back() += take << kRunHitsShift;
    else
      out.runs.push_back(address | (take << kRunHitsShift));
    out.count += take;
    out.next = address += take * stride_;
    values += take * size;
    hits -= take;
  }
  return true;
}

void Scanner::read_span(Address address, size_t size) {
  buffer_.resize(size);
  spans_.clear();
  read_split(address, size, 0);
}

void Scanner::read_split(Address address, size_t size, size_t offset) {
  if (memory_.read(address, buffer_.data() + offset, size)) {
    if (!spans_.empty() && spans_.back().offset + spans_.back().size == offset)
      spans_.back().size += size;
    else
      spans_.push_back({offset, size});
    return;
  }
  const Address end = address + size;
  Address middle = (address + size / 2 + kPage - 1) & ~Address(kPage - 1);
  if (middle >= end) middle = (address + size / 2) & ~Address(kPage - 1);
  if (middle <= address || middle >= end) return;
  read_split(address, size_t(middle - address), offset);
  read_split(middle, size_t(end - middle), offset + size_t(middle - address));
}

template <class T>
bool Scanner::scan_values(Generation &out, const ScanQuery &query, Address address,
                          const uint8_t *now, const uint8_t *before, uint64_t count) {
  T a = load_value<T>(query.value.data());
  T b = load_value<T>(query.value2.data());
  if (query.compare == Compare::Between && b < a) std::swap(a, b);
  const bool packed = stride_ == sizeof(T);
  uint64_t first = 0;
  uint64_t i = 0;
  auto flush = [&] {
    return first == i || emit(out, address + first * stride_, now + first * stride_, i - first);
  };
  for (; i < count; ++i) {
    const T value = load_value<T>(now + i * stride_);
    const bool hit = matches_query(query, value,
                                   before ? load_value<T>(before + i * sizeof(T)) : value, a, b);
    if (hit && packed) continue;
    if (!flush()) return false;
    if (hit && !emit(out, address + i * stride_, now + i * stride_, 1)) return false;
    first = i + 1;
  }
  return flush();
}

bool Scanner::scan_typed(Generation &out, const ScanQuery &query, Address address,
                         const uint8_t *now, const uint8_t *before, uint64_t count) {
  switch (type_) {
  case ValueType::I8: return scan_values<int8_t>(out, query, address, now, before, count);
  case ValueType::U8: return scan_values<uint8_t>(out, query, address, now, before, count);
  case ValueType::I16: return scan_values<int16_t>(out, query, address, now, before, count);
  case ValueType::U16: return scan_values<uint16_t>(out, query, address, now, before, count);
  case ValueType::I32: return scan_values<int32_t>(out, query, address, now, before, count);
  case ValueType::U32: return scan_values<uint32_t>(out, query, address, now, before, count);
  case ValueType::I64: return scan_values<int64_t>(out, query, address, now, before, count);
  case ValueType::U64: return scan_values<uint64_t>(out, query, address, now, before, count);
  case ValueType::F32: return scan_values<float>(out, query, address, now, before, count);
  case ValueType::F64: return scan_values<double>(out, query, address, now, before, count);
  default: return false;
  }
}

ScanStatus Scanner::first_scan(const FirstScan &scan, ScanControl &control) {
  const size_t size = value_size(scan.type);
  if (!size || scan.query.compare > Compare::Unknown) return ScanStatus::Invalid;
  reset();
  type_ = scan.type;
  stride_ = scan.alignment ? scan.alignment : size;
  auto fresh = make_generation();
  if (!fresh) return ScanStatus::Failed;

  struct Range {
    Address start;
    Address end;
  };
  std::vector<Range> ranges;
  uint64_t total_bytes = 0;
  for (const Region &region : memory_.regions()) {
    const Address start = std::max(region.start, scan.regions.start);
    const Address end = std::min({region.end, scan.regions.end, kAddressMask + 1});
    if (!(region.protection & kRead) || start >= end ||
        !wanted(scan.regions.writable, region.protection & kWrite) ||
        !wanted(scan.regions.executable, region.protection & kExecute) ||
        !wanted(scan.regions.graphics, region.protection & kGraphics) ||
        (scan.regions.exclude && scan.regions.exclude(region)))
      continue;
    ranges.push_back({start, end});
    total_bytes += end - start;
  }

  const size_t chunk = std::max(limits_.chunk_size, kPage);
  bool room = true;
  uint64_t scanned_bytes = 0;
  for (const Range &range : ranges) {
    for (Address at = range.start; room && at < range.end;) {
      if (control.cancel) return ScanStatus::Cancelled;
      const size_t step = static_cast<size_t>(std::min<uint64_t>(chunk, range.end - at));
      const Address stop = at + step;
      const size_t tail = stride_ >= size && stop % stride_ == 0 ? 0 : size - 1;
      read_span(at, static_cast<size_t>(std::min<uint64_t>(step + tail, range.end - at)));
      for (size_t i = 0; room && i < spans_.size(); ++i) {
        const Address low = ceil_div(at + spans_[i].offset, stride_) * stride_;
        const Address high = at + spans_[i].offset + spans_[i].size;
        if (low >= stop || low + size > high) continue;
        const uint64_t count =
            std::min((high - size - low) / stride_, (stop - 1 - low) / stride_) + 1;
        room = scan_typed(*fresh, scan.query, low, buffer_.data() + (low - at), nullptr, count);
      }
      at = stop;
      scanned_bytes += step;
      control.progress = static_cast<float>(double(scanned_bytes) / double(total_bytes));
      control.hits = fresh->count;
    }
  }
  if (room) control.progress = 1;
  control.hits = fresh->count;
  current_ = std::move(fresh);
  return ScanStatus::Done;
}

ScanStatus Scanner::next_scan(const ScanQuery &query, ScanControl &control) {
  if (!current_ || query.compare == Compare::Unknown || query.compare > Compare::DecreasedBy)
    return ScanStatus::Invalid;
  previous_.reset();
  auto fresh = make_generation();
  if (!fresh) return ScanStatus::Failed;
  Generation &old = *current_;
  fresh->truncated = old.truncated;

  const size_t size = value_size(type_);
  const size_t chunk = std::max(limits_.chunk_size, kPage);
  const uint64_t window_limit = chunk / size;
  const std::vector<Region> regions = memory_.regions();
  size_t region_index = 0;
  size_t run_index = 0;
  uint64_t hits_in_run = 0;
  uint64_t hit_index = 0;
  auto run_hits = [&] { return old.runs[run_index] >> kRunHitsShift; };
  auto current_address = [&] {
    return (old.runs[run_index] & kAddressMask) + hits_in_run * stride_;
  };
  auto advance = [&](uint64_t count) {
    hit_index += count;
    hits_in_run += count;
    if (hits_in_run == run_hits()) {
      ++run_index;
      hits_in_run = 0;
    }
  };

  bool room = true;
  while (room && run_index < old.runs.size()) {
    if (control.cancel) return ScanStatus::Cancelled;
    control.progress = static_cast<float>(double(hit_index) / double(old.count));
    control.hits = fresh->count;
    const Address start = current_address();
    while (region_index < regions.size() && regions[region_index].end <= start) ++region_index;
    if (region_index == regions.size()) break;
    const Region &home = regions[region_index];
    if (home.start > start || !(home.protection & kRead)) {
      const Address target = home.start > start ? home.start : home.end;
      advance(std::min(run_hits() - hits_in_run, ceil_div(target - start, stride_)));
      continue;
    }

    const Address limit = start + std::min<Address>(chunk, home.end - start);
    const uint64_t window_first = hit_index;
    Address window_end = start;
    uint64_t window_hits = 0;
    segments_.clear();
    while (run_index < old.runs.size() && window_hits < window_limit) {
      const Address address = current_address();
      if ((window_hits && address > window_end + kPage) || address + size > limit) break;
      const uint64_t take = std::min({run_hits() - hits_in_run,
                                      (limit - size - address) / stride_ + 1,
                                      window_limit - window_hits});
      segments_.push_back({address, take});
      window_end = address + (take - 1) * stride_ + size;
      window_hits += take;
      advance(take);
    }
    if (!window_hits) {
      advance(1);
      continue;
    }
    read_span(start, static_cast<size_t>(window_end - start));
    before_.resize(window_hits * size);
    if (!old.values.read(window_first * size, before_.data(), before_.size()))
      return ScanStatus::Failed;
    const uint8_t *before = before_.data();
    for (const Segment &segment : segments_) {
      if (!room) break;
      for (size_t i = 0; room && i < spans_.size(); ++i) {
        const Address low = start + spans_[i].offset;
        const Address high = low + spans_[i].size;
        if (high < segment.address + size) continue;
        const uint64_t from =
            low > segment.address ? ceil_div(low - segment.address, stride_) : 0;
        const uint64_t to =
            std::min(segment.count - 1, (high - size - segment.address) / stride_);
        if (from > to) continue;
        const Address address = segment.address + from * stride_;
        room = scan_typed(*fresh, query, address, buffer_.data() + (address - start),
                          before + from * size, to - from + 1);
      }
      before += segment.count * size;
    }
  }
  control.progress = 1;
  control.hits = fresh->count;
  previous_ = std::move(current_);
  current_ = std::move(fresh);
  return ScanStatus::Done;
}

bool Scanner::undo() {
  if (!previous_) return false;
  current_ = std::move(previous_);
  return true;
}

void Scanner::reset() {
  current_.reset();
  previous_.reset();
}

std::vector<Hit> Scanner::page(uint64_t offset, size_t limit) {
  std::vector<Hit> out;
  if (!current_ || offset >= current_->count) return out;
  limit = static_cast<size_t>(std::min<uint64_t>(limit, current_->count - offset));
  const size_t size = value_size(type_);
  std::vector<uint8_t> values(limit * size);
  if (!current_->values.read(offset * size, values.data(), values.size())) return out;
  out.reserve(limit);
  uint64_t passed = 0;
  for (const uint64_t run : current_->runs) {
    const uint64_t hits = run >> kRunHitsShift;
    for (uint64_t i = offset > passed ? offset - passed : 0; i < hits && out.size() < limit; ++i) {
      Hit hit{(run & kAddressMask) + i * stride_, {}};
      std::memcpy(hit.previous.data(), values.data() + out.size() * size, size);
      out.push_back(hit);
    }
    passed += hits;
    if (out.size() == limit) break;
  }
  return out;
}

uint64_t Scanner::ram_bytes() const {
  uint64_t bytes = 0;
  for (const Generation *generation : {current_.get(), previous_.get()})
    if (generation) bytes += generation->runs.size() * 8 + generation->values.ram_bytes();
  return bytes;
}

}
