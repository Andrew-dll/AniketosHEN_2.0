#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "table/table.hpp"

using namespace memdbg;

namespace {

std::string make_document(const std::string &entries, const char *version = "1") {
  return std::string("{\"format\":\"memdbg-table\",\"version\":") + version + ",\"entries\":[" + entries + "]}";
}

void test_round_trip() {
  AddressTable table;
  TableEntry health_entry;
  health_entry.label = "Health \"HP\"\n\\ żółć 🎮";
  health_entry.type = ValueType::F32;
  health_entry.address = 0x7f0012a000;
  health_entry.active = true;
  health_entry.frozen_value = "100.5";
  health_entry.mode = FreezeMode::NeverDecrease;
  table.add(health_entry);

  TableEntry name_entry;
  name_entry.label = "Name";
  name_entry.type = ValueType::Utf16;
  name_entry.length = 32;
  name_entry.pointer = PointerPath{"eboot.bin", 0x1a2b3c, {0x10, -8, 0}};
  name_entry.frozen_value = "Zoë";
  table.add(name_entry);

  TableEntry raw_entry;
  raw_entry.type = ValueType::Bytes;
  raw_entry.length = 3;
  raw_entry.pointer = PointerPath{"", 0xffffffffffffff00ull, {}};
  table.add(raw_entry);

  const std::string text = table.export_json("PPSA15508", "01.004.000");
  AddressTable restored;
  restored.add(TableEntry{});
  const ImportReport report = restored.import_json(text);
  CHECK(report.ok && report.imported == 3 && report.skipped.empty());
  CHECK(report.title_id == "PPSA15508" && report.game_version == "01.004.000");
  const std::vector<TableEntry> entries = restored.entries();
  CHECK(entries.size() == 3);
  if (entries.size() != 3) return;
  CHECK(entries[0].label == health_entry.label && entries[0].type == ValueType::F32 &&
        entries[0].address == 0x7f0012a000 && entries[0].frozen_value == "100.5" &&
        entries[0].mode == FreezeMode::NeverDecrease);
  CHECK(!entries[0].active && entries[0].id > 1);
  CHECK(entries[1].pointer && entries[1].pointer->module == "eboot.bin" &&
        entries[1].pointer->base == 0x1a2b3c &&
        entries[1].pointer->offsets == std::vector<int64_t>({0x10, -8, 0}) &&
        entries[1].length == 32 && entries[1].frozen_value == "Zoë");
  CHECK(entries[2].pointer && entries[2].pointer->base == 0xffffffffffffff00ull &&
        entries[2].pointer->offsets.empty() && !entries[2].frozen_value);
  CHECK(restored.export_json("PPSA15508", "01.004.000") == text);

  FakeMemory memory;
  memory.map(0x7f0012a000, std::vector<uint8_t>(8));
  restored.set_memory(&memory);
  CHECK(restored.tick().writes == 0);

  CHECK(restored.import_json(text, false).imported == 3 && restored.entries().size() == 6);
  CHECK(AddressTable().export_json("\xff", "") ==
        make_document("\n", "1,\"titleId\":\"\",\"gameVersion\":\"\"") + "\n");
}

void test_tolerant() {
  AddressTable table;
  const ImportReport report = table.import_json(
      " {\"future\":{\"a\":[1,2.5e3,true,null]},\"version\":1,\"format\":\"memdbg-table\",\"entries\":[\n"
      "{\"type\":\"i32\",\"address\":\"0x10\",\"color\":\"red\",\"label\":\"a\\u017c\\ud83c\\udfae\\t\"},\n"
      "{\"type\":\"i128\",\"address\":\"0x10\"},\n"
      "{\"type\":\"i32\"},\n"
      "{\"type\":\"i32\",\"address\":16},\n"
      "{\"type\":\"utf8\",\"address\":\"0x10\"},\n"
      "{\"type\":\"utf8\",\"address\":\"0x10\",\"length\":2.5},\n"
      "{\"type\":\"utf16\",\"address\":\"0x10\",\"length\":3},\n"
      "{\"type\":\"u8\",\"address\":\"0x10\",\"frozenValue\":\"300\"},\n"
      "{\"type\":\"u8\",\"address\":\"0x10\",\"freezeMode\":\"sometimes\"},\n"
      "{\"type\":\"u8\",\"pointer\":{\"base\":\"0x10\"}},\n"
      "{\"type\":\"u8\",\"pointer\":{\"base\":\"0x10\",\"offsets\":[\"0x8\",8]}},\n"
      "{\"type\":\"u8\",\"pointer\":\"0x10\"},\n"
      "{\"type\":\"u8\",\"address\":\"0x10\",\"label\":5},\n"
      "\"text\", 7, null, [],\n"
      "{\"type\":\"bytes\",\"length\":2,\"address\":\"32\",\"frozenValue\":\"AB CD\",\"frozen\":true}\n"
      "]} \n");
  CHECK(report.ok && report.imported == 2 && report.skipped.size() == 16);
  CHECK(report.title_id.empty() && report.skipped[0] == "entry 1: unknown type");
  CHECK(report.skipped[1] == "entry 2: bad address" &&
        report.skipped[6] == "entry 7: frozen value does not fit the type");
  const std::vector<TableEntry> entries = table.entries();
  CHECK(entries.size() == 2 && entries[0].label == "aż🎮\t" &&
        entries[1].address == 32 && !entries[1].active);
}

void test_rejected() {
  AddressTable table;
  const uint32_t kept_id = table.add(TableEntry{});
  const std::string valid_entry = "{\"type\":\"u8\",\"address\":\"0x10\"}";
  std::string oversized = make_document(valid_entry);
  oversized.resize(kTableMaxDocument + 1, ' ');
  const std::string rejected_documents[] = {
      "",
      " ",
      "[]",
      "null",
      "{",
      "{}",
      "{\"format\":\"memdbg-table\"}",
      "{\"format\":\"other\",\"version\":1,\"entries\":[]}",
      "{\"format\":\"memdbg-table\",\"version\":\"1\",\"entries\":[]}",
      "{\"format\":\"memdbg-table\",\"version\":1}",
      "{\"format\":\"memdbg-table\",\"version\":1,\"entries\":{}}",
      make_document(valid_entry, "2"),
      make_document(valid_entry, "0"),
      make_document(valid_entry, "1.5"),
      make_document(valid_entry) + "x",
      make_document(valid_entry + ","),
      make_document(valid_entry + " " + valid_entry),
      make_document("{\"type\":\"u8\",\"address\":\"0x10\",}"),
      make_document("{type:\"u8\"}"),
      make_document("{\"type\":\"u8\",\"label\":\"a\nb\"}"),
      make_document("{\"label\":\"\\x\"}"),
      make_document("{\"label\":\"\\ud83c\"}"),
      make_document("{\"label\":\"\\udfae\"}"),
      make_document("{\"label\":\"\\u12g4\"}"),
      make_document("{\"label\":\"\xff\"}"),
      make_document("{\"label\":\"open}"),
      make_document("{\"n\":01}"),
      make_document("{\"n\":1.}"),
      make_document("{\"n\":-}"),
      make_document("{\"n\":1e}"),
      make_document("{\"n\":tru}"),
      make_document("{\"n\":'a'}"),
      std::string(40, '[') + std::string(40, ']'),
      make_document(std::string(40, '[') + std::string(40, ']')),
      oversized,
  };
  for (const std::string &text : rejected_documents) {
    const ImportReport report = table.import_json(text);
    CHECK(!report.ok && !report.error.empty() && report.imported == 0);
  }
  CHECK(table.import_json(make_document(valid_entry, "2")).error ==
        "table format is newer than this build");
  CHECK(table.entries().size() == 1 && table.entries()[0].id == kept_id);

  AddressTable boundary;
  std::string at_limit = make_document(valid_entry);
  at_limit.resize(kTableMaxDocument, ' ');
  const ImportReport at_limit_report = boundary.import_json(at_limit);
  CHECK(at_limit_report.ok && at_limit_report.imported == 1);

  std::string bad_entries;
  for (size_t i = 0; i < 70; i++) {
    bad_entries += (i ? "," : "") + std::string("{\"type\":\"bad\"}");
  }
  AddressTable limited;
  const ImportReport limited_report = limited.import_json(make_document(bad_entries));
  CHECK(limited_report.ok && limited_report.imported == 0 &&
        limited_report.skipped.size() == 64 &&
        limited_report.skipped.front() == "entry 0: unknown type" &&
        limited_report.skipped.back() == "entry 63: unknown type");

  const std::string whole = make_document(
      valid_entry +
      ",{\"type\":\"utf8\",\"length\":4,\"label\":\"\\u00e9\\\\\","
      "\"pointer\":{\"module\":\"m\",\"base\":\"0x1\",\"offsets\":[\"-0x8\"]}}");
  for (size_t cut = 0; cut < whole.size(); cut++) {
    CHECK(!table.import_json(whole.substr(0, cut)).ok);
  }
  CHECK(table.import_json(whole).imported == 2);

  std::string many_entries;
  for (size_t i = 0; i < kTableMaxEntries + 5; i++) {
    many_entries += (i ? "," : "") + valid_entry;
  }
  const ImportReport capped = table.import_json(make_document(many_entries));
  CHECK(capped.ok && capped.imported == kTableMaxEntries && capped.skipped.size() == 5);
  CHECK(table.import_json(make_document(valid_entry), false).imported == 0 &&
        table.entries().size() == kTableMaxEntries);
}

}

TEST_MAIN({
  test_round_trip();
  test_tolerant();
  test_rejected();
})
