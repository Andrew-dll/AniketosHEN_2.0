#include <aniketos/plugin_ui_bridge.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <string_view>

namespace aniketos::plugin_bridge {
namespace {

constexpr size_t kSnapshotHeaderSize = 16;
constexpr size_t kContributionHeaderSize = 16;
constexpr size_t kMaxNodeIdLength = 63;
constexpr size_t kMaxValueLength = 255;
constexpr size_t kMaxWireTextSize = std::numeric_limits<uint16_t>::max();

bool is_valid_message_type(MessageType type) noexcept {
  return type == MessageType::Snapshot || type == MessageType::Action;
}

bool contains_nul(std::string_view value) noexcept {
  return value.find('\0') != std::string_view::npos;
}

class Reader {
public:
  explicit Reader(std::span<const uint8_t> bytes) noexcept : bytes_(bytes) {}

  bool take(size_t count, std::span<const uint8_t> &out) noexcept {
    if (offset_ > bytes_.size() || count > bytes_.size() - offset_)
      return false;
    out = bytes_.subspan(offset_, count);
    offset_ += count;
    return true;
  }

  bool u16(uint16_t &out) noexcept {
    std::span<const uint8_t> value;
    if (!take(2, value))
      return false;
    out = static_cast<uint16_t>(value[0]) |
          (static_cast<uint16_t>(value[1]) << 8);
    return true;
  }

  bool u32(uint32_t &out) noexcept {
    std::span<const uint8_t> value;
    if (!take(4, value))
      return false;
    out = 0;
    for (unsigned i = 0; i < 4; ++i)
      out |= static_cast<uint32_t>(value[i]) << (i * 8);
    return true;
  }

  bool u64(uint64_t &out) noexcept {
    std::span<const uint8_t> value;
    if (!take(8, value))
      return false;
    out = 0;
    for (unsigned i = 0; i < 8; ++i)
      out |= static_cast<uint64_t>(value[i]) << (i * 8);
    return true;
  }

  bool text(size_t count, std::string &out) {
    std::span<const uint8_t> value;
    if (!take(count, value) ||
        std::find(value.begin(), value.end(), uint8_t{0}) != value.end())
      return false;
    if (value.empty()) {
      out.clear();
      return true;
    }
    out.assign(reinterpret_cast<const char *>(value.data()), value.size());
    return true;
  }

  size_t offset() const noexcept { return offset_; }

private:
  std::span<const uint8_t> bytes_;
  size_t offset_ = 0;
};

void append_u16(std::vector<uint8_t> &out, uint16_t value) {
  out.push_back(static_cast<uint8_t>(value));
  out.push_back(static_cast<uint8_t>(value >> 8));
}

void append_u32(std::vector<uint8_t> &out, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i)
    out.push_back(static_cast<uint8_t>(value >> (i * 8)));
}

void append_u64(std::vector<uint8_t> &out, uint64_t value) {
  for (unsigned i = 0; i < 8; ++i)
    out.push_back(static_cast<uint8_t>(value >> (i * 8)));
}

void append_text(std::vector<uint8_t> &out, std::string_view value) {
  out.insert(out.end(), value.begin(), value.end());
}

void set_error(std::string *error, std::string_view message) {
  if (error)
    error->assign(message);
}

}

bool encode_frame_header(const FrameHeader &header,
                         std::span<uint8_t, kFrameHeaderSize> out) {
  if (header.payload_size > kMaxPayloadSize ||
      !is_valid_message_type(header.type))
    return false;
  std::fill(out.begin(), out.end(), uint8_t{0});
  for (unsigned i = 0; i < 4; ++i) {
    out[i] = static_cast<uint8_t>(kMagic >> (i * 8));
    out[8 + i] = static_cast<uint8_t>(header.payload_size >> (i * 8));
  }
  out[4] = static_cast<uint8_t>(kVersion);
  out[5] = static_cast<uint8_t>(kVersion >> 8);
  const uint16_t type = static_cast<uint16_t>(header.type);
  out[6] = static_cast<uint8_t>(type);
  out[7] = static_cast<uint8_t>(type >> 8);
  return true;
}

bool decode_frame_header(std::span<const uint8_t, kFrameHeaderSize> encoded,
                         FrameHeader &out) {
  Reader reader(encoded);
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t type = 0;
  uint32_t payload_size = 0;
  uint32_t reserved = 0;
  if (!reader.u32(magic) || !reader.u16(version) || !reader.u16(type) ||
      !reader.u32(payload_size) || !reader.u32(reserved) ||
      magic != kMagic || version != kVersion || reserved != 0 ||
      payload_size > kMaxPayloadSize)
    return false;
  const MessageType message_type = static_cast<MessageType>(type);
  if (!is_valid_message_type(message_type))
    return false;
  out.type = message_type;
  out.payload_size = payload_size;
  return true;
}

bool encode_snapshot(const plugin_ui::RegistrySnapshot &snapshot,
                     std::vector<uint8_t> &out, std::string *error) {
  out.clear();
  if (snapshot.contributions.size() > kMaxContributions) {
    set_error(error, "snapshot has too many contributions");
    return false;
  }
  append_u64(out, snapshot.generation);
  append_u32(out, static_cast<uint32_t>(snapshot.contributions.size()));
  append_u32(out, 0);
  for (const plugin_ui::ContributionSnapshot &entry : snapshot.contributions) {
    if (entry.handle == 0 || entry.owner.empty() ||
        entry.owner.size() > kMaxWireTextSize || contains_nul(entry.owner) ||
        !entry.document || entry.document->plugin_id != entry.owner) {
      set_error(error, "snapshot contains an invalid contribution");
      out.clear();
      return false;
    }
    std::vector<uint8_t> document;
    if (plugin_ui::encode_document(*entry.document, document, error) !=
        plugin_ui::Status::Ok) {
      out.clear();
      return false;
    }
    const size_t record_size =
        kContributionHeaderSize + entry.owner.size() + document.size();
    if (record_size > kMaxPayloadSize - out.size()) {
      set_error(error, "snapshot exceeds the bridge payload limit");
      out.clear();
      return false;
    }
    append_u64(out, entry.handle);
    append_u16(out, static_cast<uint16_t>(entry.owner.size()));
    append_u16(out, 0);
    append_u32(out, static_cast<uint32_t>(document.size()));
    append_text(out, entry.owner);
    out.insert(out.end(), document.begin(), document.end());
  }
  return true;
}

bool decode_snapshot(std::span<const uint8_t> encoded,
                     plugin_ui::RegistrySnapshot &out, std::string *error) {
  out = {};
  if (encoded.size() < kSnapshotHeaderSize ||
      encoded.size() > kMaxPayloadSize)
    return false;
  Reader reader(encoded);
  plugin_ui::RegistrySnapshot decoded;
  uint32_t count = 0;
  uint32_t reserved = 0;
  if (!reader.u64(decoded.generation) || !reader.u32(count) ||
      !reader.u32(reserved) || reserved != 0 || count > kMaxContributions)
    return false;
  decoded.contributions.reserve(count);
  for (uint32_t index = 0; index < count; ++index) {
    plugin_ui::ContributionSnapshot entry;
    uint16_t owner_size = 0;
    uint16_t entry_reserved = 0;
    uint32_t document_size = 0;
    if (!reader.u64(entry.handle) || !reader.u16(owner_size) ||
        !reader.u16(entry_reserved) || !reader.u32(document_size) ||
        entry.handle == 0 || owner_size == 0 || entry_reserved != 0 ||
        document_size < plugin_ui::kDocumentHeaderSize ||
        document_size > plugin_ui::kMaxEncodedSize ||
        !reader.text(owner_size, entry.owner))
      return false;
    std::span<const uint8_t> document_bytes;
    if (!reader.take(document_size, document_bytes))
      return false;
    auto document = std::make_shared<plugin_ui::Document>();
    if (plugin_ui::decode_document(document_bytes, *document, error) !=
            plugin_ui::Status::Ok ||
        document->plugin_id != entry.owner)
      return false;
    entry.document = std::move(document);
    decoded.contributions.push_back(std::move(entry));
  }
  if (reader.offset() != encoded.size())
    return false;
  out = std::move(decoded);
  return true;
}

bool encode_action(const ActionRequest &action, std::vector<uint8_t> &out) {
  out.clear();
  if (action.handle == 0 || action.node_id.empty() ||
      action.node_id.size() > kMaxNodeIdLength ||
      action.value.size() > kMaxValueLength ||
      contains_nul(action.node_id) || contains_nul(action.value))
    return false;
  append_u64(out, action.handle);
  append_u16(out, static_cast<uint16_t>(action.node_id.size()));
  append_u16(out, static_cast<uint16_t>(action.value.size()));
  append_u32(out, 0);
  append_text(out, action.node_id);
  append_text(out, action.value);
  return true;
}

bool decode_action(std::span<const uint8_t> encoded, ActionRequest &out) {
  out = {};
  Reader reader(encoded);
  ActionRequest decoded;
  uint16_t node_size = 0;
  uint16_t value_size = 0;
  uint32_t reserved = 0;
  if (!reader.u64(decoded.handle) || !reader.u16(node_size) ||
      !reader.u16(value_size) || !reader.u32(reserved) ||
      decoded.handle == 0 || node_size == 0 ||
      node_size > kMaxNodeIdLength || value_size > kMaxValueLength ||
      reserved != 0 || !reader.text(node_size, decoded.node_id) ||
      !reader.text(value_size, decoded.value))
    return false;
  if (reader.offset() != encoded.size())
    return false;
  out = std::move(decoded);
  return true;
}

bool encode_ui_event(const plugin_ui::ActionEvent &event,
                     std::vector<uint8_t> &out) {
  out.clear();
  const std::string *texts[] = {&event.contribution_id, &event.page_id,
                                &event.node_id, &event.value};
  if (event.owner.empty() || contains_nul(event.owner) || event.handle == 0 ||
      event.sequence == 0 || event.contribution_id.empty() ||
      event.page_id.empty() || event.node_id.empty())
    return false;
  for (const std::string *value : texts) {
    if (value->size() > kMaxWireTextSize || contains_nul(*value))
      return false;
  }
  append_u32(out, kUiActionEventId);
  append_u32(out, kUiEventAbiVersion);
  append_u64(out, event.sequence);
  append_u64(out, event.handle);
  append_u32(out, static_cast<uint32_t>(event.value_type));
  for (const std::string *value : texts)
    append_u16(out, static_cast<uint16_t>(value->size()));
  for (const std::string *value : texts)
    append_text(out, *value);
  return true;
}

}
