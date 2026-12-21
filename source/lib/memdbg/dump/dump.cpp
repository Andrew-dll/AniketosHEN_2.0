#include "dump/dump.hpp"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

namespace memdbg {
namespace {

constexpr size_t kPageSize = 16 * 1024;

bool write_all(int fd, const uint8_t *data, size_t size) {
  while (size) {
    const ssize_t written = ::write(fd, data, size);
    if (written < 0 && errno == EINTR) continue;
    if (written <= 0) {
      if (written == 0) errno = EIO;
      return false;
    }
    data += written;
    size -= static_cast<size_t>(written);
  }
  return true;
}

std::string sanitize_component(std::string_view text, size_t max_length) {
  std::string result;
  result.reserve(std::min(text.size(), max_length));
  for (const char c : text.substr(0, max_length)) {
    const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                         c == '.' || c == '_' || c == '-';
    result += allowed ? c : '_';
  }
  if (result.find_first_not_of('.') == std::string::npos) return {};
  if (result.front() == '.') result.front() = '_';
  return result;
}

void read_or_zero(MemoryAccess &memory, Address address, uint8_t *out, size_t size, uint64_t &unreadable) {
  if (memory.read(address, out, size)) return;
  for (size_t offset = 0; offset < size;) {
    const Address current = address + offset;
    const size_t piece =
        std::min(kPageSize - static_cast<size_t>(current % kPageSize), size - offset);
    if (!memory.read(current, out + offset, piece)) {
      std::memset(out + offset, 0, piece);
      unreadable += piece;
    }
    offset += piece;
  }
}

}

DumpResult dump_range(MemoryAccess &memory, Address start, Address end, const std::string &path,
                      const DumpProgress &progress, size_t chunk_size) {
  DumpResult result;
  if (start >= end) {
    result.error = "the range is empty";
    return result;
  }
  chunk_size = std::max(chunk_size / kPageSize, size_t{1}) * kPageSize;
  std::vector<Region> regions = memory.regions();
  std::erase_if(regions, [&](const Region &region) {
    return !(region.protection & kRead) || region.end <= start || region.start >= end;
  });
  std::vector<uint8_t> buffer(chunk_size);
  const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    const int error_number = errno;
    result.error = std::string("the file cannot be made: ") + std::strerror(error_number);
    return result;
  }
  size_t region_index = 0;
  Address address = start;
  while (address < end) {
    if (progress && !progress(result.written)) {
      result.cancelled = true;
      break;
    }
    while (region_index < regions.size() && regions[region_index].end <= address) region_index++;
    const bool mapped = region_index < regions.size() && regions[region_index].start <= address;
    const Address limit = mapped ? std::min(regions[region_index].end, end)
                                 : region_index < regions.size()
                                       ? std::min(regions[region_index].start, end)
                                       : end;
    const size_t size = static_cast<size_t>(std::min<uint64_t>(limit - address, chunk_size));
    if (mapped) {
      read_or_zero(memory, address, buffer.data(), size, result.unreadable);
    } else {
      std::memset(buffer.data(), 0, size);
      result.unreadable += size;
    }
    if (!write_all(fd, buffer.data(), size)) {
      const int error_number = errno;
      result.error = std::string("writing the file failed: ") + std::strerror(error_number);
      break;
    }
    address += size;
    result.written += size;
  }
  const int close_errno = ::close(fd) != 0 ? errno : 0;
  if (close_errno && result.error.empty() && !result.cancelled)
    result.error = std::string("closing the file failed: ") + std::strerror(close_errno);
  if (progress && !result.cancelled && result.error.empty()) progress(result.written);
  if (result.cancelled || !result.error.empty()) {
    ::unlink(path.c_str());
    result.written = 0;
  }
  return result;
}

std::string dump_file_name(std::string_view owner, std::string_view label, Address start, Address end) {
  std::string name = sanitize_component(owner, 32);
  if (name.empty()) name = "memory";
  const std::string label_part = sanitize_component(label, 48);
  if (!label_part.empty()) name += "-" + label_part;
  char suffix[48];
  std::snprintf(suffix, sizeof(suffix), "-0x%" PRIx64 "-0x%" PRIx64 ".bin", start, end);
  return name + suffix;
}

}
