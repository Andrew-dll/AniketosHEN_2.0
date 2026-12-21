#include "glue/glue.hpp"
#include "server/tests/support.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace memdbg;
using namespace memdbg_test;

namespace {

Reply wait_for_scan(Server &server, const std::string &session) {
  Reply status;
  for (int attempt = 0; attempt < 5000; ++attempt) {
    status = call(server, "GET", "/api/v1/scan/status?session=" + session);
    if (status.text("state") != "running") break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return status;
}

void run() {
  FakeMemory memory;
  for (int i = 0; i < 8; ++i)
    memory.map(0x100000 + i * 0x100000, std::vector<uint8_t>(64 * 1024, static_cast<uint8_t>(i + 1)));
  api::FakeProcesses processes;
  processes.add({42, "eboot.bin", "PPSA01234"}, &memory);
  GlueOptions options;
  options.max_ram_bytes = 96 * 1024;
  const std::unique_ptr<api::Backend> backend = make_backend(options);
  Server server(processes, *backend);
  const std::string session = attach(server);
  const std::string session_prefix = "{\"session\":\"" + session + "\"";

  CHECK(call(server, "POST", "/api/v1/scan/first",
             session_prefix + ",\"type\":\"i32\",\"compare\":\"unknown\"}").status == 200);
  Reply status = wait_for_scan(server, session);
  CHECK(status.text("state") == "done" && status.flag("truncated") && status.has("covered"));
  const std::string covered_text = status.text("covered");
  const double covered = std::stod(covered_text);
  const uint64_t hit_count = std::stoull(status.text("count"));
  CHECK(covered > 0.05 && covered < 0.5 && hit_count > 16384u && hit_count < 8u * 16384u);

  CHECK(call(server, "POST", "/api/v1/scan/next", session_prefix + ",\"compare\":\"unchanged\"}").status == 200);
  status = wait_for_scan(server, session);
  CHECK(status.flag("truncated") && status.text("covered") == covered_text);

  CHECK(call(server, "POST", "/api/v1/scan/first",
             session_prefix + ",\"type\":\"i32\",\"compare\":\"exact\",\"value\":\"0x03030303\"}").status == 200);
  status = wait_for_scan(server, session);
  CHECK(status.text("count") == "16384" && !status.flag("truncated") && !status.has("covered"));

  const auto import_entries = [](int amount) {
    std::string list;
    for (int i = 0; i < amount; ++i) {
      if (i) list += ',';
      list += "{\"address\":\"0x100000\",\"type\":\"u8\"}";
    }
    return ",\"entries\":[" + list + "]}";
  };
  CHECK(call(server, "POST", "/api/v1/table/import", session_prefix + import_entries(1000)).text("imported") == "1000");
  const Reply full = call(server, "POST", "/api/v1/table/import", session_prefix + import_entries(30));
  CHECK(full.status == 400 && full.text("error").find("entries[24]") == 0 &&
        full.text("error").find("nothing was imported") != std::string::npos);
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items().size() == 1000);
  CHECK(call(server, "POST", "/api/v1/table/import", session_prefix + import_entries(24)).text("imported") == "24");
  CHECK(call(server, "GET", "/api/v1/table?session=" + session).json.items().size() == 1024);
}

}

TEST_MAIN({ run(); })
