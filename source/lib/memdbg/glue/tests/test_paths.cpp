#include "glue/glue.hpp"
#include "server/tests/support.hpp"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace memdbg;
using namespace memdbg_test;

namespace {

std::string session_prefix(const std::string &session) { return "{\"session\":\"" + session + "\""; }

void put_pointer(std::vector<uint8_t> &memory, size_t offset, uint64_t value) {
  std::memcpy(memory.data() + offset, &value, sizeof(value));
}

void start_game(FakeMemory &memory, Address executable, Address heap, uint32_t value) {
  std::vector<uint8_t> data(0x4000, 0);
  std::vector<uint8_t> bytes(0x4000, 0);
  put_pointer(data, 0x120, heap + 0x1000);
  put_pointer(bytes, 0x1018, heap + 0x2000);
  std::memcpy(bytes.data() + 0x2048, &value, sizeof(value));
  memory.map(executable, std::vector<uint8_t>(0x4000, 0x90), kRead | kExecute, "executable");
  memory.map(executable + 0x4000, data, kRead | kWrite, "executable");
  memory.map(heap, bytes, kRead | kWrite, "anon:heap");
}

Reply wait_for_search(Server &server, const std::string &session) {
  Reply status;
  for (int attempt = 0; attempt < 2000; ++attempt) {
    status = call(server, "GET", "/api/v1/search/status?session=" + session);
    if (status.text("state") != "running") break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return status;
}

void run() {
  GlueOptions options;
  options.tick_ms = 10;
  const std::unique_ptr<api::Backend> backend = make_backend(options);
  std::string pointer_json;
  {
    FakeMemory memory;
    start_game(memory, 0x400000, 0x20000000, 100);
    api::FakeProcesses processes;
    processes.add({42, "eboot.bin", "PPSA01234"}, &memory);
    FakeMemory bare_memory;
    Server server(processes, *backend);
    const std::string session = attach(server);
    const std::string fields = session_prefix(session);
    CHECK(call(server, "POST", "/api/v1/search/paths",
               fields + ",\"target\":\"0x20002048\",\"depth\":4,"
                        "\"regions\":{\"writable\":true,\"executable\":false}}").status == 200);
    Reply status = wait_for_search(server, session);
    CHECK(status.text("state") == "done" && status.text("count") == "1" && status.text("kind") == "paths");
    const Reply page = call(server, "GET", "/api/v1/search/results?session=" + session);
    const json::Value &item = page.at("items").items()[0];
    CHECK(item.find("address")->text() == "0x404120" && item.find("module")->text() == "executable+0x4120" &&
          item.find("resolved")->text() == "0x20002048");
    pointer_json = json::serialize(*item.find("pointer"));
    CHECK(pointer_json == "{\"module\":\"executable\",\"base\":\"0x4120\",\"offsets\":[\"0x18\",\"0x48\"]}");
    CHECK(call(server, "POST", "/api/v1/search/pointers",
               fields + ",\"target\":\"0x20002048\",\"maxOffset\":\"0x48\"}").status == 200);
    CHECK(wait_for_search(server, session).text("count") == "1");
    CHECK(!call(server, "GET", "/api/v1/search/results?session=" + session).at("items").items()[0].find("pointer"));

    bare_memory.map(0x10000, std::vector<uint8_t>(0x4000, 0), kRead | kWrite, "");
    processes.add({43, "eboot.bin", "PPSA09999"}, &bare_memory);
    const std::string other_session = call(server, "POST", "/api/v1/attach", "{\"pid\":43}").text("session");
    CHECK(call(server, "POST", "/api/v1/search/paths",
               session_prefix(other_session) + ",\"target\":\"0x10010\"}").status == 200);
    status = wait_for_search(server, other_session);
    CHECK(status.text("state") == "failed" && status.text("error").find("executable or library") != std::string::npos);
  }

  FakeMemory memory;
  start_game(memory, 0x900000, 0x31000000, 55);
  api::FakeProcesses processes;
  processes.add({77, "eboot.bin", "PPSA01234"}, &memory);
  Server server(processes, *backend);
  const std::string session = call(server, "POST", "/api/v1/attach", "{\"pid\":77}").text("session");
  const std::string fields = session_prefix(session);
  Reply entry = call(server, "POST", "/api/v1/table",
                     fields + ",\"label\":\"HP\",\"type\":\"u32\",\"pointer\":" + pointer_json + "}");
  CHECK(entry.status == 200 && entry.text("address") == "0x31002048" && entry.text("value") == "55" &&
        !entry.has("module"));
  CHECK(json::serialize(entry.at("pointer")) == pointer_json);
  const std::string entry_path = "/api/v1/table/" + entry.text("id") + "?session=" + session;
  CHECK(call(server, "PATCH", entry_path, "{\"frozen\":true,\"frozenValue\":999}").status == 200);
  uint32_t current = 0;
  for (int attempt = 0; attempt < 500 && current != 999; ++attempt) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    memory.read(0x31002048, &current, sizeof(current));
  }
  CHECK(current == 999);

  entry = call(server, "POST", "/api/v1/table",
               fields + ",\"type\":\"u64\",\"pointer\":{\"module\":\"executable\",\"base\":\"0x4120\",\"offsets\":[]}}");
  CHECK(entry.text("address") == "0x904120" && entry.text("module") == "executable+0x4120");
  const Reply exported = call(server, "GET", "/api/v1/table/export?session=" + session);
  CHECK(json::serialize(exported.at("entries")) ==
        "[{\"label\":\"HP\",\"pointer\":" + pointer_json + ",\"type\":\"u32\"},"
        "{\"label\":\"\",\"pointer\":{\"module\":\"executable\",\"base\":\"0x4120\",\"offsets\":[]},\"type\":\"u64\"}]");
}

}

TEST_MAIN({ run(); })
