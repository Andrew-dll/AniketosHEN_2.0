#include "connect/mdns.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <utility>

namespace web::mdns {
namespace {

constexpr uint16_t kClassIn = 1;
constexpr uint16_t kClassAny = 255;
constexpr uint16_t kTopBit = 0x8000;
constexpr size_t kLocalSuffixLength = 6;

enum RecordIndex : size_t {
  kRecordA = 0,
  kRecordSrv = 1,
  kRecordTxt = 2,
  kRecordServicePtr = 3,
  kRecordServicesPtr = 4,
  kOwnRecordCount = 5,
};

char ascii_lower(char c) {
  if (c >= 'A' && c <= 'Z')
    return static_cast<char>(c - 'A' + 'a');
  return c;
}

bool is_ascii_alnum(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

std::string to_lower(std::string text) {
  for (char &c : text)
    c = ascii_lower(c);
  return text;
}

struct Reader {
  const uint8_t *data;
  size_t size;
  size_t at = 0;
  bool ok = true;

  uint16_t u16() {
    if (at + 2 > size) {
      ok = false;
      return 0;
    }
    const uint16_t value = static_cast<uint16_t>((data[at] << 8) | data[at + 1]);
    at += 2;
    return value;
  }

  uint32_t u32() {
    const uint32_t high = u16();
    const uint32_t low = u16();
    return (high << 16) | low;
  }

  std::string name_at(size_t pos, size_t *end) {
    std::string name;
    bool jumped = false;
    for (;;) {
      if (pos >= size) {
        ok = false;
        return {};
      }
      const uint8_t length = data[pos];
      if ((length & 0xC0) == 0xC0) {
        if (pos + 1 >= size) {
          ok = false;
          return {};
        }
        const size_t target = (static_cast<size_t>(length & 0x3F) << 8) | data[pos + 1];
        if (!jumped && end)
          *end = pos + 2;
        if (target < 12 || target >= pos) {
          ok = false;
          return {};
        }
        jumped = true;
        pos = target;
        continue;
      }
      if (length & 0xC0) {
        ok = false;
        return {};
      }
      if (length == 0) {
        if (!jumped && end)
          *end = pos + 1;
        return name;
      }
      if (pos + 1 + length > size ||
          name.size() + length + (name.empty() ? 0 : 1) > 253) {
        ok = false;
        return {};
      }
      if (!name.empty())
        name += '.';
      name.append(reinterpret_cast<const char *>(data + pos + 1), length);
      pos += 1 + length;
    }
  }

  std::string name() {
    size_t end = at;
    std::string value = name_at(at, &end);
    at = end;
    return value;
  }
};

bool read_record(Reader &reader, Record &record, bool &keep) {
  record.name = reader.name();
  record.type = reader.u16();
  const uint16_t record_class = reader.u16();
  record.ttl = reader.u32();
  const uint16_t data_length = reader.u16();
  if (!reader.ok || reader.at + data_length > reader.size)
    return false;
  const size_t data_end = reader.at + data_length;
  record.flush = (record_class & kTopBit) != 0;
  keep = (record_class & ~kTopBit) == kClassIn;
  Reader rdata_reader{reader.data, data_end, reader.at};
  if (record.type == kTypeA) {
    if (data_length != 4)
      return false;
    record.ip = rdata_reader.u32();
  } else if (record.type == kTypePtr) {
    record.target = rdata_reader.name();
  } else if (record.type == kTypeSrv) {
    rdata_reader.u16();
    rdata_reader.u16();
    record.port = rdata_reader.u16();
    record.target = rdata_reader.name();
  } else if (record.type == kTypeTxt) {
    while (rdata_reader.at < data_end) {
      const uint8_t length = reader.data[rdata_reader.at++];
      if (rdata_reader.at + length > data_end) {
        rdata_reader.ok = false;
        break;
      }
      if (length)
        record.txt.emplace_back(reinterpret_cast<const char *>(reader.data + rdata_reader.at),
                                length);
      rdata_reader.at += length;
    }
  }
  reader.at = data_end;
  return rdata_reader.ok;
}

struct Writer {
  std::string out;
  std::map<std::string, size_t> names;

  void u16(uint16_t value) {
    out += static_cast<char>(value >> 8);
    out += static_cast<char>(value & 0xff);
  }

  void u32(uint32_t value) {
    u16(static_cast<uint16_t>(value >> 16));
    u16(static_cast<uint16_t>(value));
  }

  void name(const std::string &dotted, bool compress = true) {
    size_t pos = 0;
    while (pos < dotted.size()) {
      const std::string rest = to_lower(dotted.substr(pos));
      if (compress) {
        const auto found = names.find(rest);
        if (found != names.end()) {
          u16(static_cast<uint16_t>(0xC000 | found->second));
          return;
        }
        if (out.size() < 0x3FFF)
          names.emplace(rest, out.size());
      }
      size_t dot = dotted.find('.', pos);
      if (dot == std::string::npos)
        dot = dotted.size();
      const size_t length = std::min<size_t>(dot - pos, 63);
      out += static_cast<char>(length);
      out.append(dotted, pos, length);
      pos = dot + 1;
    }
    out += '\0';
  }
};

void write_rdata(Writer &writer, const Record &record, bool compress) {
  const size_t length_at = writer.out.size();
  writer.u16(0);
  switch (record.type) {
  case kTypeA:
    writer.u32(record.ip);
    break;
  case kTypePtr:
    writer.name(record.target, compress);
    break;
  case kTypeSrv:
    writer.u16(0);
    writer.u16(0);
    writer.u16(record.port);
    writer.name(record.target, false);
    break;
  case kTypeTxt:
    if (record.txt.empty())
      writer.out += '\0';
    for (const std::string &entry : record.txt) {
      const size_t length = std::min<size_t>(entry.size(), 255);
      writer.out += static_cast<char>(length);
      writer.out.append(entry, 0, length);
    }
    break;
  default:
    break;
  }
  const size_t length = writer.out.size() - length_at - 2;
  writer.out[length_at] = static_cast<char>(length >> 8);
  writer.out[length_at + 1] = static_cast<char>(length & 0xff);
}

void write_record(Writer &writer, const Record &record) {
  writer.name(record.name);
  writer.u16(record.type);
  writer.u16(static_cast<uint16_t>(kClassIn | (record.flush ? kTopBit : 0)));
  writer.u32(record.ttl);
  write_rdata(writer, record, true);
}

std::string rdata(const Record &record) {
  Record normalized = record;
  normalized.target = to_lower(normalized.target);
  Writer writer;
  write_rdata(writer, normalized, false);
  return writer.out.substr(2);
}

bool same_record(const Record &a, const Record &b) {
  return a.type == b.type && same_name(a.name, b.name) && rdata(a) == rdata(b);
}

bool ends_with_name(const std::string &name, const std::string &suffix) {
  return name.size() > suffix.size() + 1 &&
         name[name.size() - suffix.size() - 1] == '.' &&
         same_name(name.substr(name.size() - suffix.size()), suffix);
}
}

bool same_name(const std::string &a, const std::string &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (ascii_lower(a[i]) != ascii_lower(b[i]))
      return false;
  return true;
}

std::string txt_value(const std::vector<std::string> &txt, const char *key) {
  const size_t key_length = std::strlen(key);
  for (const std::string &entry : txt)
    if (entry.size() > key_length && entry[key_length] == '=' &&
        same_name(entry.substr(0, key_length), key))
      return entry.substr(key_length + 1);
  return {};
}

bool parse(const uint8_t *data, size_t size, Message &out) {
  out = Message{};
  Reader reader{data, size};
  out.id = reader.u16();
  const uint16_t flags = reader.u16();
  const uint16_t counts[4] = {reader.u16(), reader.u16(), reader.u16(), reader.u16()};
  if (!reader.ok || (flags & 0x7800) != 0)
    return false;
  out.response = (flags & 0x8000) != 0;
  for (uint16_t i = 0; i < counts[0]; ++i) {
    Question question;
    question.name = reader.name();
    question.type = reader.u16();
    const uint16_t question_class = reader.u16();
    question.unicast = (question_class & kTopBit) != 0;
    if (!reader.ok)
      return false;
    if ((question_class & ~kTopBit) == kClassIn || (question_class & ~kTopBit) == kClassAny)
      out.questions.push_back(std::move(question));
  }
  std::vector<Record> *sections[3] = {&out.answers, &out.authority, &out.additional};
  for (int section = 0; section < 3; ++section) {
    for (uint16_t i = 0; i < counts[section + 1]; ++i) {
      Record record;
      bool keep = false;
      if (!read_record(reader, record, keep))
        return false;
      if (keep)
        sections[section]->push_back(std::move(record));
    }
  }
  return true;
}

std::string build(const Message &msg) {
  Writer writer;
  writer.u16(msg.id);
  writer.u16(msg.response ? 0x8400 : 0);
  writer.u16(static_cast<uint16_t>(msg.questions.size()));
  writer.u16(static_cast<uint16_t>(msg.answers.size()));
  writer.u16(static_cast<uint16_t>(msg.authority.size()));
  writer.u16(static_cast<uint16_t>(msg.additional.size()));
  for (const Question &question : msg.questions) {
    writer.name(question.name);
    writer.u16(question.type);
    writer.u16(static_cast<uint16_t>(kClassIn | (question.unicast ? kTopBit : 0)));
  }
  for (const auto *section : {&msg.answers, &msg.authority, &msg.additional})
    for (const Record &record : *section)
      write_record(writer, record);
  return writer.out;
}

bool valid_host(const std::string &host) {
  if (host.empty() || host.size() > kMaxHost || host.front() == '-' || host.back() == '-')
    return false;
  return std::all_of(host.begin(), host.end(),
                     [](char c) { return is_ascii_alnum(c) || c == '-'; });
}

std::string pick_host(const std::string &setting, const std::string &console_name,
                      const std::string &id) {
  if (valid_host(setting))
    return to_lower(setting);
  std::string slug;
  for (char c : to_lower(console_name)) {
    if (c == '\'')
      continue;
    if (is_ascii_alnum(c))
      slug += c;
    else if (!slug.empty() && slug.back() != '-')
      slug += '-';
  }
  if (slug.rfind("ps5-", 0) != 0)
    slug = "ps5-" + slug;
  if (slug.size() > kMaxHost)
    slug.resize(kMaxHost);
  while (!slug.empty() && slug.back() == '-')
    slug.pop_back();
  if (slug.size() > 4 && valid_host(slug))
    return slug;
  std::string code;
  for (char c : id) {
    const char lower = ascii_lower(c);
    if (is_ascii_alnum(lower))
      code += lower;
    if (code.size() == 4)
      break;
  }
  return code.empty() ? "ps5" : "ps5-" + code;
}

std::string next_host(const std::string &host) {
  unsigned counter = 1;
  std::string base = host;
  const size_t dash = host.rfind('-');
  if (dash != std::string::npos && dash + 1 < host.size() && host.size() - dash <= 4 &&
      std::all_of(host.begin() + dash + 1, host.end(),
                  [](char c) { return c >= '0' && c <= '9'; })) {
    counter = 0;
    for (size_t i = dash + 1; i < host.size(); ++i)
      counter = counter * 10 + static_cast<unsigned>(host[i] - '0');
    base = host.substr(0, dash);
  }
  const std::string suffix = "-" + std::to_string(counter + 1);
  if (base.size() + suffix.size() > kMaxHost)
    base.resize(kMaxHost - suffix.size());
  while (!base.empty() && base.back() == '-')
    base.pop_back();
  return base + suffix;
}

std::vector<Record> own_records(const Self &self, uint32_t ttl) {
  const std::string host = self.host + ".local";
  const std::string instance = self.host + "." + kService;
  std::vector<Record> records(kOwnRecordCount);
  records[kRecordA].name = host;
  records[kRecordA].type = kTypeA;
  records[kRecordA].ip = self.ip;
  records[kRecordSrv].name = instance;
  records[kRecordSrv].type = kTypeSrv;
  records[kRecordSrv].port = self.port;
  records[kRecordSrv].target = host;
  records[kRecordTxt].name = instance;
  records[kRecordTxt].type = kTypeTxt;
  records[kRecordTxt].txt = self.txt;
  records[kRecordServicePtr].name = kService;
  records[kRecordServicePtr].type = kTypePtr;
  records[kRecordServicePtr].target = instance;
  records[kRecordServicesPtr].name = kServices;
  records[kRecordServicesPtr].type = kTypePtr;
  records[kRecordServicesPtr].target = kService;
  for (size_t i = 0; i < records.size(); ++i) {
    records[i].ttl = ttl;
    records[i].flush = i < kRecordServicePtr;
  }
  return records;
}

Answer answer(const Message &query, const std::vector<Record> &own) {
  Answer result;
  if (query.response)
    return result;
  bool any_match = false;
  bool all_unicast = true;
  const auto is_known = [&](const Record &record) {
    for (const Record &known : query.answers)
      if (same_record(known, record) && known.ttl >= record.ttl / 2)
        return true;
    return false;
  };
  const auto add_unique = [](std::vector<size_t> &indices, size_t index) {
    if (std::find(indices.begin(), indices.end(), index) == indices.end())
      indices.push_back(index);
  };
  for (const Question &question : query.questions) {
    for (size_t i = 0; i < own.size(); ++i) {
      if (!same_name(question.name, own[i].name) ||
          (question.type != kTypeAny && question.type != own[i].type))
        continue;
      any_match = true;
      all_unicast = all_unicast && question.unicast;
      if (!is_known(own[i]))
        add_unique(result.answers, i);
    }
  }
  if (own.size() == kOwnRecordCount) {
    for (size_t index : result.answers) {
      if (index == kRecordServicePtr) {
        add_unique(result.additional, kRecordSrv);
        add_unique(result.additional, kRecordTxt);
        add_unique(result.additional, kRecordA);
      } else if (index == kRecordSrv) {
        add_unique(result.additional, kRecordA);
      }
    }
  }
  std::erase_if(result.additional, [&](size_t index) {
    return std::find(result.answers.begin(), result.answers.end(), index) != result.answers.end() ||
           is_known(own[index]);
  });
  result.unicast = any_match && all_unicast;
  return result;
}

Message make_reply(const Message &query, const std::vector<Record> &own, const Answer &reply,
                   bool legacy) {
  Message message;
  message.response = true;
  const auto prepare = [&](size_t index) {
    Record record = own[index];
    if (legacy) {
      record.ttl = std::min<uint32_t>(record.ttl, 10);
      record.flush = false;
    }
    return record;
  };
  for (size_t index : reply.answers)
    message.answers.push_back(prepare(index));
  for (size_t index : reply.additional)
    message.additional.push_back(prepare(index));
  if (legacy) {
    message.id = query.id;
    message.questions = query.questions;
    for (Question &question : message.questions)
      question.unicast = false;
  }
  return message;
}

bool conflicts(const Message &message, const std::vector<Record> &own, bool probing) {
  const auto clashes = [&](const Record &theirs, bool by_order) {
    for (size_t i = 0; i < own.size() && i < kRecordServicePtr; ++i) {
      const Record &mine = own[i];
      if (!same_name(theirs.name, mine.name) || theirs.type != mine.type)
        continue;
      const std::string theirs_data = rdata(theirs);
      const std::string mine_data = rdata(mine);
      if (by_order ? theirs_data > mine_data : theirs_data != mine_data)
        return true;
    }
    return false;
  };
  if (message.response) {
    for (const auto *section : {&message.answers, &message.additional})
      for (const Record &record : *section)
        if (clashes(record, false))
          return true;
    return false;
  }
  if (probing) {
    for (const Record &record : message.authority)
      if (clashes(record, true))
        return true;
  }
  return false;
}

Message probe(const std::vector<Record> &own) {
  Message message;
  message.questions.push_back({own[kRecordA].name, kTypeAny, false});
  message.questions.push_back({own[kRecordSrv].name, kTypeAny, false});
  for (size_t i = kRecordA; i <= kRecordTxt; ++i) {
    message.authority.push_back(own[i]);
    message.authority.back().flush = false;
  }
  return message;
}

Message browse() {
  Message message;
  message.questions.push_back({kService, kTypePtr, false});
  return message;
}

std::vector<Peer> peers_in(const Message &message) {
  std::vector<Peer> peers;
  if (!message.response)
    return peers;
  std::vector<const Record *> records;
  for (const auto *section : {&message.answers, &message.additional})
    for (const Record &record : *section)
      records.push_back(&record);
  const auto find_record = [&](const std::string &name, uint16_t type) -> const Record * {
    for (const Record *record : records)
      if (record->type == type && same_name(record->name, name))
        return record;
    return nullptr;
  };
  const size_t service_length = std::strlen(kService);
  for (const Record *srv : records) {
    if (srv->type != kTypeSrv || !ends_with_name(srv->name, kService))
      continue;
    const Record *txt = find_record(srv->name, kTypeTxt);
    const Record *address = find_record(srv->target, kTypeA);
    Peer peer;
    peer.instance = srv->name.substr(0, srv->name.size() - service_length - 1);
    peer.ttl = srv->ttl;
    if (peer.ttl && (!txt || !address))
      continue;
    if (txt) {
      peer.id = txt_value(txt->txt, "id");
      peer.name = txt_value(txt->txt, "name");
      peer.model = txt_value(txt->txt, "model");
      peer.fw = txt_value(txt->txt, "fw");
      peer.ver = txt_value(txt->txt, "ver");
      peer.pin = txt_value(txt->txt, "pin") == "1";
    }
    if (address)
      peer.ip = address->ip;
    peer.port = srv->port;
    const std::string &target = srv->target;
    peer.host = target.size() > kLocalSuffixLength &&
                        same_name(target.substr(target.size() - kLocalSuffixLength), ".local")
                    ? target.substr(0, target.size() - kLocalSuffixLength)
                    : target;
    if (peer.ttl && peer.id.empty())
      continue;
    peers.push_back(std::move(peer));
  }
  for (const Record *ptr : records) {
    if (ptr->type != kTypePtr || ptr->ttl != 0 || !same_name(ptr->name, kService) ||
        !ends_with_name(ptr->target, kService) || find_record(ptr->target, kTypeSrv))
      continue;
    Peer peer;
    peer.instance = ptr->target.substr(0, ptr->target.size() - service_length - 1);
    peers.push_back(std::move(peer));
  }
  return peers;
}
}
