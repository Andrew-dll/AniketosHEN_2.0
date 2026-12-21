#include "server/server.hpp"

#include "dump/dump.hpp"
#include "server/json.hpp"
#include "server/values.hpp"
#include "view/view.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <sys/statvfs.h>

namespace memdbg {

using namespace api;
using http::Request;
using http::Response;
using json::Value;

namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMaxLabelBytes = 128;
constexpr size_t kMaxPointerOffsets = 16;
constexpr uint32_t kDefaultEntryLength = 16;
constexpr uint32_t kInspectBytes = 64;
constexpr int64_t kModulesFreshMs = 30000;

Response json_response(const Value &value) {
  Response response;
  response.body = json::serialize(value);
  return response;
}

Response bad_request(std::string_view text) {
  return http::error_response(400, text);
}

struct Job {
  enum class State { Idle, Running, Done, Cancelled, Failed };
  State state = State::Idle;
  std::unique_ptr<JobControl> control;
  Clock::time_point started{};
  int64_t elapsed_ms = 0;
  double progress = 0;
  uint64_t count = 0;
  bool truncated = false;
  std::string error;
};

constexpr const char *kJobStateNames[] = {"idle", "running", "done", "cancelled", "failed"};

const char *job_state_name(Job::State state) {
  return kJobStateNames[static_cast<size_t>(state)];
}

bool job_running(const Job &job) {
  return job.state == Job::State::Running;
}

void cancel_job(Job &job) {
  if (job_running(job)) job.control->cancel();
}

int64_t ms_since(Clock::time_point start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
}

struct Session {
  std::string id;
  ProcessInfo process;
  std::unique_ptr<MemoryAccess> memory;
  std::unique_ptr<MemoryAccess> view_memory;
  std::unique_ptr<ScanService> scan;
  std::unique_ptr<TableService> table;
  std::unique_ptr<SearchService> search;
  std::unique_ptr<ViewService> view;

  std::mutex mutex;
  Job scan_job;
  Job search_job;
  Job dump_job;
  std::thread worker;
  std::function<void(const std::string &)> log;
  bool scanned = false;
  double scan_covered = 1;
  ValueType scan_type = ValueType::I32;
  uint32_t scan_alignment = 1;
  std::string search_kind;
  Address search_target = 0;
  std::string dump_file;
  std::string dump_path;
  Address dump_start = 0;
  Address dump_end = 0;
  uint64_t dump_unreadable = 0;
  ModuleMap modules;
  Clock::time_point modules_at{};
  bool modules_known = false;

  ~Session() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (scan_job.control) scan_job.control->cancel();
      if (search_job.control) search_job.control->cancel();
      if (dump_job.control) dump_job.control->cancel();
    }
    if (worker.joinable()) worker.join();
  }

  bool busy() const {
    return job_running(scan_job) || job_running(search_job) || job_running(dump_job);
  }

  bool start(Job &job, std::string label, std::string detail,
             std::function<JobResult(JobControl &)> work,
             std::function<void(Job &)> finish) {
    if (busy()) return false;
    std::string job_name = label + " " + id + " pid " + std::to_string(process.pid);
    if (log) log("start " + job_name + ": " + detail);
    if (worker.joinable()) worker.join();
    job = Job();
    job.state = Job::State::Running;
    job.control = std::make_unique<JobControl>();
    job.started = Clock::now();
    JobControl *control = job.control.get();
    worker = std::thread([this, &job, control, job_name = std::move(job_name), work = std::move(work),
                          finish = std::move(finish)] {
      const JobResult result = work(*control);
      std::lock_guard<std::mutex> lock(mutex);
      job.elapsed_ms = ms_since(job.started);
      job.progress = control->progress();
      finish(job);
      job.error = result.error;
      if (!result.ok) {
        job.state = Job::State::Failed;
      } else if (control->cancelled()) {
        job.state = Job::State::Cancelled;
      } else {
        job.state = Job::State::Done;
        job.progress = 1;
      }
      if (log) {
        const std::string line = std::string(job_state_name(job.state)) + " " + job_name + ": " +
                                 std::to_string(job.count) + (job.truncated ? " (truncated)" : "") +
                                 " in " + std::to_string(job.elapsed_ms) + " ms" +
                                 (result.ok ? "" : ", " + result.error);
        log(line);
      }
    });
    return true;
  }
};

Value job_json(const Job &job) {
  const bool running = job_running(job);
  const double progress = running ? job.control->progress() : job.progress;
  Value out = Value::object();
  out.set("state", job_state_name(job.state));
  out.set("progress", std::isfinite(progress) ? std::clamp(progress, 0.0, 1.0) : 0.0);
  out.set("count", running ? job.control->found() : job.count);
  out.set("truncated", job.truncated);
  out.set("elapsedMs", running ? ms_since(job.started) : job.elapsed_ms);
  if (job.state == Job::State::Failed)
    out.set("error", job.error.empty() ? "failed" : job.error);
  return out;
}

const Value *find_field(const Value &body, std::string_view key) {
  const Value *value = body.find(key);
  return value && !value->is_null() ? value : nullptr;
}

bool u64_field(const Value &body, std::string_view key, bool required, uint64_t &out,
               std::string &error) {
  const Value *value = find_field(body, key);
  if (!value) {
    if (required) error = std::string(key) + " is required";
    return !required;
  }
  if (parse_u64(*value, out)) return true;
  error = std::string(key) + ": not an address or unsigned number";
  return false;
}

bool bool_field(const Value &body, std::string_view key, bool &out, std::string &error) {
  const Value *value = find_field(body, key);
  if (!value) return true;
  if (!value->is_bool()) {
    error = std::string(key) + ": not true or false";
    return false;
  }
  out = value->boolean();
  return true;
}

bool string_field(const Value &body, std::string_view key, bool required, std::string &out,
                  std::string &error) {
  const Value *value = find_field(body, key);
  if (!value) {
    if (required) error = std::string(key) + " is required";
    return !required;
  }
  if (!value->is_string()) {
    error = std::string(key) + ": not a string";
    return false;
  }
  out = value->text();
  return true;
}

bool type_field(const Value &body, ValueType &out, std::string &error) {
  const Value *value = find_field(body, "type");
  if (!value) return true;
  if (value->is_string() && parse_type(value->text(), out)) return true;
  error = "type: one of i8 u8 i16 u16 i32 u32 i64 u64 f32 f64 bytes utf8 utf16";
  return false;
}

Value query_object(const Request &request) {
  Value out = Value::object();
  for (const auto &pair : request.query) {
    if (!out.find(pair.first)) out.set(pair.first, Value(pair.second));
  }
  return out;
}

bool regions_field(const Value &body, RegionFilter &out, std::string &error) {
  const Value *regions = find_field(body, "regions");
  if (!regions) return true;
  if (!regions->is_object()) {
    error = "regions: not an object";
    return false;
  }
  const auto read_flag = [&](const char *name, auto &target) {
    if (!find_field(*regions, name)) return true;
    bool value = false;
    if (!bool_field(*regions, name, value, error)) return false;
    target = value;
    return true;
  };
  if (!read_flag("writable", out.writable) || !read_flag("executable", out.executable) ||
      !read_flag("graphics", out.graphics))
    return false;
  if (!bool_field(*regions, "system", out.system, error)) return false;
  if (!u64_field(*regions, "start", false, out.start, error) ||
      !u64_field(*regions, "end", false, out.end, error))
    return false;
  if (out.start >= out.end) {
    error = "regions: start must be below end";
    return false;
  }
  return true;
}

std::string filter_text(const RegionFilter &filter) {
  std::string out;
  const auto append = [&](const char *name, const auto &value) {
    if (value) out += std::string(name) + (*value ? "=yes " : "=no ");
  };
  append("writable", filter.writable);
  append("executable", filter.executable);
  append("graphics", filter.graphics);
  if (!filter.system) out += "system=no ";
  if (filter.start != 0 || filter.end != UINT64_MAX)
    out += hex_address(filter.start) + "-" + hex_address(filter.end) + " ";
  if (out.empty()) return "all";
  out.pop_back();
  return out;
}

bool search_regions(const Value &body, RegionFilter &out, std::string &error) {
  if (find_field(body, "regions")) return regions_field(body, out, error);
  out.writable = true;
  out.executable = false;
  out.graphics = false;
  out.system = false;
  return true;
}

std::string protection_text(uint32_t protection) {
  std::string out = "---";
  if (protection & kRead) out[0] = 'r';
  if (protection & kWrite) out[1] = 'w';
  if (protection & kExecute) out[2] = 'x';
  return out;
}

Value ranges_json(const std::vector<ByteRange> &ranges) {
  Value out = Value::array();
  for (const ByteRange &range : ranges) {
    Value item = Value::array();
    item.push(static_cast<uint64_t>(range.offset));
    item.push(static_cast<uint64_t>(range.length));
    out.push(std::move(item));
  }
  return out;
}

void clamp_window(MemoryWindow &window, std::vector<ByteRange> *changed, uint32_t size) {
  window.bytes.resize(size);
  const auto clamp_ranges = [size](std::vector<ByteRange> &ranges) {
    for (ByteRange &range : ranges) {
      range.offset = std::min(range.offset, size);
      range.length = std::min(range.length, size - range.offset);
    }
    ranges.erase(std::remove_if(ranges.begin(), ranges.end(),
                                [](const ByteRange &range) { return range.length == 0; }),
                 ranges.end());
  };
  clamp_ranges(window.readable);
  if (changed) clamp_ranges(*changed);
}

Value live_value(MemoryAccess &memory, Address address, ValueType type, size_t size) {
  std::vector<uint8_t> bytes(size);
  if (size == 0 || address + size < address || !memory.read(address, bytes.data(), size))
    return Value();
  return decode_value(type, bytes.data(), size);
}

uint32_t entry_byte_size(ValueType type, uint32_t length) {
  const size_t fixed = value_size(type);
  return fixed != 0 ? static_cast<uint32_t>(fixed) : length;
}

bool fit_table_value(ValueType type, uint32_t length, std::vector<uint8_t> &bytes,
                     const char *name, std::string &error) {
  const uint32_t size = entry_byte_size(type, length);
  if (bytes.size() > size) {
    error = std::string(name) + ": too long";
    return false;
  }
  if (type == ValueType::Bytes && bytes.size() != size) {
    error = std::string(name) + ": wrong length";
    return false;
  }
  if (bytes.size() < size) bytes.resize(size, 0);
  return true;
}

const char *freeze_mode_name(api::FreezeMode mode) {
  switch (mode) {
  case api::FreezeMode::NeverDecrease: return "never_decrease";
  case api::FreezeMode::NeverIncrease: return "never_increase";
  default: return "exact";
  }
}

bool parse_freeze_mode(const std::string &text, api::FreezeMode &mode) {
  if (text == "exact") mode = api::FreezeMode::Exact;
  else if (text == "never_decrease") mode = api::FreezeMode::NeverDecrease;
  else if (text == "never_increase") mode = api::FreezeMode::NeverIncrease;
  else return false;
  return true;
}

Value pointer_json(const TableEntry &entry) {
  Value offsets = Value::array();
  for (const int64_t offset : entry.offsets) offsets.push(hex_offset(offset));
  Value out = Value::object();
  if (!entry.module.empty()) out.set("module", entry.module);
  out.set("base", hex_address(entry.base));
  out.set("offsets", std::move(offsets));
  return out;
}

void set_module(Value &item, const ModuleMap &module_map, Address address) {
  const std::string text = module_relative(module_map, address);
  if (!text.empty()) item.set("module", text);
}

std::string format_megabytes(uint64_t bytes) {
  constexpr uint64_t kBytesPerMiB = 1ull << 20;
  const uint64_t mebibytes = bytes / kBytesPerMiB + (bytes % kBytesPerMiB != 0 ? 1 : 0);
  return std::to_string(mebibytes) + " MB";
}

Value entry_json(MemoryAccess &memory, const ModuleMap &module_map, const TableEntry &entry) {
  const uint32_t size = entry_byte_size(entry.type, entry.length);
  Value out = Value::object();
  out.set("id", entry.id);
  out.set("label", entry.label);
  out.set("address", entry.resolved ? Value(hex_address(entry.address)) : Value());
  if (entry.resolved) set_module(out, module_map, entry.address);
  if (entry.has_pointer) out.set("pointer", pointer_json(entry));
  out.set("type", type_name(entry.type));
  if (value_size(entry.type) == 0) out.set("length", static_cast<uint64_t>(entry.length));
  out.set("value", entry.resolved ? live_value(memory, entry.address, entry.type, size) : Value());
  out.set("frozen", entry.frozen);
  out.set("freezeMode", freeze_mode_name(entry.freeze_mode));
  if (entry.frozen)
    out.set("frozenValue", decode_value(entry.type, entry.frozen_value.data(), entry.frozen_value.size()));
  return out;
}

}

struct Server::Impl {
  ProcessSource &processes;
  Backend &backend;
  ServerOptions options;
  http::Router router;
  std::unique_ptr<http::Server> transport;
  std::mutex mutex;
  std::vector<std::shared_ptr<Session>> sessions;
  uint64_t next_session = 1;

  Impl(ProcessSource &source, Backend &services, ServerOptions settings)
      : processes(source), backend(services), options(settings) {
    add_routes();
  }

  struct Call {
    Value body = Value::object();
    Value query = Value::object();
    std::shared_ptr<Session> session;
  };

  using Method = Response (Impl::*)(const Request &, Call &);

  void add_route(const char *method, const char *path, Method handler, bool needs_session = true) {
    router.add(method, path, [this, handler, needs_session](const Request &request) {
      Call call;
      call.query = query_object(request);
      if (request.method == "GET") {
        call.body = call.query;
      } else if (!request.body.empty()) {
        std::string error;
        if (!json::parse(request.body, call.body, error))
          return bad_request("bad JSON: " + error);
        if (!call.body.is_object())
          return bad_request("the body must be a JSON object");
      }
      if (needs_session) {
        const Value *session_id = find_field(call.body, "session");
        if (!session_id) session_id = find_field(call.query, "session");
        if (!session_id || !session_id->is_string() || session_id->text().empty())
          return bad_request("session is required");
        call.session = find_session(session_id->text());
        if (!call.session) return http::error_response(404, "no such session");
      }
      return (this->*handler)(request, call);
    });
  }

  void add_routes() {
    add_route("GET", "/api/v1/info", &Impl::info, false);
    add_route("GET", "/api/v1/processes", &Impl::process_list, false);
    add_route("POST", "/api/v1/attach", &Impl::attach, false);
    add_route("POST", "/api/v1/detach", &Impl::detach);
    add_route("GET", "/api/v1/regions", &Impl::regions);
    add_route("GET", "/api/v1/modules", &Impl::module_list);
    add_route("POST", "/api/v1/scan/first", &Impl::scan_first);
    add_route("POST", "/api/v1/scan/next", &Impl::scan_next);
    add_route("GET", "/api/v1/scan/status", &Impl::scan_status);
    add_route("POST", "/api/v1/scan/cancel", &Impl::scan_cancel);
    add_route("POST", "/api/v1/scan/reset", &Impl::scan_reset);
    add_route("POST", "/api/v1/scan/undo", &Impl::scan_undo);
    add_route("GET", "/api/v1/scan/results", &Impl::scan_results);
    add_route("POST", "/api/v1/read", &Impl::read);
    add_route("POST", "/api/v1/write", &Impl::write);
    add_route("GET", "/api/v1/table", &Impl::table_list);
    add_route("POST", "/api/v1/table", &Impl::table_add);
    add_route("GET", "/api/v1/table/export", &Impl::table_export);
    add_route("POST", "/api/v1/table/import", &Impl::table_import);
    add_route("PATCH", "/api/v1/table/{id}", &Impl::table_patch);
    add_route("DELETE", "/api/v1/table/{id}", &Impl::table_remove);
    add_route("POST", "/api/v1/search/pattern", &Impl::search_pattern);
    add_route("POST", "/api/v1/search/text", &Impl::search_text);
    add_route("POST", "/api/v1/search/pointers", &Impl::search_pointers);
    add_route("POST", "/api/v1/search/paths", &Impl::search_paths);
    add_route("GET", "/api/v1/search/status", &Impl::search_status);
    add_route("POST", "/api/v1/search/cancel", &Impl::search_cancel);
    add_route("GET", "/api/v1/search/results", &Impl::search_results);
    add_route("GET", "/api/v1/view/inspect", &Impl::view_inspect);
    add_route("GET", "/api/v1/view/changes", &Impl::view_changes);
    add_route("POST", "/api/v1/dump", &Impl::dump_start);
    add_route("GET", "/api/v1/dump/status", &Impl::dump_status);
    add_route("POST", "/api/v1/dump/cancel", &Impl::dump_cancel);
  }

  std::shared_ptr<Session> find_session(const std::string &id) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto &session : sessions) {
      if (session->id == id) return session;
    }
    return nullptr;
  }

  static Value session_json(const Session &session) {
    Value out = Value::object();
    out.set("session", session.id);
    out.set("pid", session.process.pid);
    out.set("name", session.process.name);
    out.set("titleId", session.process.title_id);
    return out;
  }

  Response info(const Request &, Call &) {
    std::lock_guard<std::mutex> lock(mutex);
    const bool attached = !sessions.empty();
    Value out = Value::object();
    out.set("version", 1);
    out.set("attached", attached);
    if (attached) out.set("pid", sessions.back()->process.pid);
    Value list = Value::array();
    for (const auto &session : sessions) list.push(session_json(*session));
    out.set("sessions", std::move(list));
    return json_response(out);
  }

  Response process_list(const Request &, Call &) {
    std::vector<ProcessInfo> list = processes.list();
    std::stable_partition(list.begin(), list.end(),
                          [](const ProcessInfo &process) { return !process.title_id.empty(); });
    if (options.running_title) {
      const std::string running = options.running_title();
      if (running.empty()) {
        list.clear();
      } else {
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&running](const ProcessInfo &process) {
                                    return process.title_id != running;
                                  }),
                   list.end());
      }
    }
    Value out = Value::array();
    for (const ProcessInfo &process : list) {
      Value item = Value::object();
      item.set("pid", process.pid);
      item.set("name", process.name);
      item.set("titleId", process.title_id);
      out.push(std::move(item));
    }
    return json_response(out);
  }

  Response attach(const Request &, Call &call) {
    uint64_t pid = 0;
    std::string error;
    if (!u64_field(call.body, "pid", true, pid, error)) return bad_request(error);
    if (pid == 0 || pid > static_cast<uint64_t>(INT32_MAX)) return bad_request("pid: out of range");
    auto session = std::make_shared<Session>();
    bool found = false;
    for (const ProcessInfo &process : processes.list()) {
      if (process.pid == static_cast<int>(pid)) {
        session->process = process;
        found = true;
      }
    }
    if (!found) return http::error_response(404, "no such process");
    if (options.running_title) {
      const std::string running = options.running_title();
      if (running.empty() || session->process.title_id != running)
        return http::error_response(403, "only the running game can be attached");
    }
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (sessions.size() >= options.max_sessions)
        return http::error_response(429, "too many sessions: detach one first");
    }
    session->memory = processes.open(static_cast<int>(pid));
    if (!session->memory) return http::error_response(500, "cannot open the process");
    session->scan = backend.make_scan(*session->memory);
    session->table = backend.make_table(*session->memory);
    session->search = backend.make_search(*session->memory);
    session->view_memory = make_map_cache(*session->memory);
    session->view = backend.make_view(*session->view_memory);
    session->log = options.log;
    if (!session->scan || !session->table || !session->search || !session->view)
      return http::error_response(500, "cannot start a session");
    std::lock_guard<std::mutex> lock(mutex);
    if (sessions.size() >= options.max_sessions)
      return http::error_response(429, "too many sessions: detach one first");
    char id[48];
    std::snprintf(id, sizeof(id), "s%llu-%08x", static_cast<unsigned long long>(next_session++),
                  static_cast<unsigned>(Clock::now().time_since_epoch().count() & 0xffffffff));
    session->id = id;
    sessions.push_back(session);
    return json_response(session_json(*session));
  }

  Response detach(const Request &, Call &call) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      sessions.erase(std::remove(sessions.begin(), sessions.end(), call.session), sessions.end());
    }
    Value out = Value::object();
    out.set("detached", true);
    return json_response(out);
  }

  static const ModuleMap &cached_modules(Session &session, bool refresh = false,
                                         const std::vector<Region> *region_map = nullptr) {
    if (region_map || refresh || !session.modules_known ||
        ms_since(session.modules_at) > kModulesFreshMs) {
      session.modules = map_modules(region_map ? *region_map : session.memory->regions());
      session.modules_at = Clock::now();
      session.modules_known = true;
    }
    return session.modules;
  }

  Response module_list(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    Value out = Value::array();
    for (const Module &module : cached_modules(*call.session, true).modules) {
      Value item = Value::object();
      item.set("name", module.name);
      item.set("kind", module.kind == RegionKind::Executable ? "executable" : "library");
      item.set("base", hex_address(module.base));
      item.set("end", hex_address(module.end));
      item.set("size", module.size);
      item.set("protection", protection_text(module.protection));
      item.set("regions", static_cast<uint64_t>(module.regions));
      out.push(std::move(item));
    }
    return json_response(out);
  }

  Response regions(const Request &, Call &call) {
    Value out = Value::array();
    const std::vector<Region> map = call.session->memory->regions();
    {
      std::lock_guard<std::mutex> lock(call.session->mutex);
      cached_modules(*call.session, true, &map);
    }
    for (const Region &region : map) {
      Value item = Value::object();
      item.set("start", hex_address(region.start));
      item.set("end", hex_address(region.end));
      item.set("size", static_cast<uint64_t>(region.end - region.start));
      item.set("protection", protection_text(region.protection));
      item.set("graphics", (region.protection & kGraphics) != 0);
      item.set("name", region.name);
      out.push(std::move(item));
    }
    return json_response(out);
  }

  bool parse_scan_request(const Value &body, bool first, ValueType type, ScanRequest &out,
                          std::string &error) {
    std::string compare;
    if (!string_field(body, "compare", true, compare, error)) return false;
    if (!parse_compare(compare, out.compare)) {
      error = "compare: unknown";
      return false;
    }
    out.type = type;
    const Compare c = out.compare;
    const bool text_like = value_size(type) == 0;
    const bool allowed_first = c == Compare::Exact || c == Compare::Not || c == Compare::Greater ||
                               c == Compare::Less || c == Compare::Between || c == Compare::Unknown;
    if (first ? !allowed_first : c == Compare::Unknown) {
      error = first ? "compare: not possible in a first scan"
                    : "compare: unknown is for the first scan only";
      return false;
    }
    if (text_like && c != Compare::Exact &&
        (first || (c != Compare::Not && c != Compare::Changed && c != Compare::Unchanged))) {
      error = std::string("compare: not possible for ") + type_name(type);
      return false;
    }
    const bool needs_value = c == Compare::Exact || c == Compare::Not || c == Compare::Greater ||
                             c == Compare::Less || c == Compare::Between ||
                             c == Compare::IncreasedBy || c == Compare::DecreasedBy;
    if (needs_value) {
      const Value *value = find_field(body, "value");
      if (!value) {
        error = "value is required for this compare";
        return false;
      }
      if (!encode_value(type, *value, out.value, &out.decimals, error)) return false;
      if (out.value.size() > options.max_value_bytes) {
        error = "value: too long";
        return false;
      }
    }
    if (c == Compare::Between) {
      const Value *value2 = find_field(body, "value2");
      if (!value2) {
        error = "value2 is required for between";
        return false;
      }
      int decimals2 = 0;
      if (!encode_value(type, *value2, out.value2, &decimals2, error)) {
        error.insert(5, "2");
        return false;
      }
      if (out.value2.size() > options.max_value_bytes) {
        error = "value2: too long";
        return false;
      }
      out.decimals = std::max(out.decimals, decimals2);
    }
    if (const Value *tolerance_value = find_field(body, "tolerance")) {
      double tolerance = 0;
      char *end = nullptr;
      if (tolerance_value->is_number()) {
        const std::string &literal = tolerance_value->text();
        tolerance = std::strtod(literal.c_str(), &end);
        if (end != literal.c_str() + literal.size()) end = nullptr;
      }
      if (!end || !std::isfinite(tolerance) || tolerance < 0) {
        error = "tolerance: not a number of 0 or more";
        return false;
      }
      if (type != ValueType::F32 && type != ValueType::F64) {
        error = "tolerance: for f32 and f64 only";
        return false;
      }
      out.tolerance = tolerance;
    }
    if (!first) return true;
    uint64_t alignment = text_like ? 1ull : static_cast<uint64_t>(value_size(type));
    if (!u64_field(body, "alignment", false, alignment, error)) return false;
    if (alignment < 1 || alignment > 4096) {
      error = "alignment: 1 to 4096";
      return false;
    }
    out.alignment = static_cast<uint32_t>(alignment);
    return regions_field(body, out.regions, error);
  }

  static Value scan_json(const Session &session) {
    Value out = job_json(session.scan_job);
    if (session.scanned) out.set("type", type_name(session.scan_type));
    if (session.scan_job.truncated && !job_running(session.scan_job) && session.scan_covered < 1)
      out.set("covered", session.scan_covered);
    return out;
  }

  Response start_scan(Session &session, bool first, const ScanRequest &request) {
    ScanService *scan = session.scan.get();
    static constexpr const char *kCompareNames[] = {
        "exact",   "not",       "greater",   "less",      "between",   "unknown",
        "changed", "unchanged", "increased", "decreased", "increased_by", "decreased_by"};
    const std::string detail = std::string(type_name(request.type)) + " " +
                               kCompareNames[static_cast<size_t>(request.compare)] +
                               (first ? ", " + filter_text(request.regions) : "");
    const bool started = session.start(
        session.scan_job, first ? "scan first" : "scan next", detail,
        [scan, first, request](JobControl &control) {
          if (first) scan->reset();
          return first ? scan->first(request, control) : scan->next(request, control);
        },
        [scan, first, &session](Job &job) {
          job.count = scan->count();
          job.truncated = scan->truncated();
          if (first) session.scan_covered = job.truncated ? std::clamp(job.progress, 0.0, 1.0) : 1;
        });
    if (!started) return http::error_response(409, "a scan or search is already running");
    if (first) {
      session.scanned = true;
      session.scan_type = request.type;
      session.scan_alignment = request.alignment;
      session.scan_covered = 1;
    }
    return json_response(scan_json(session));
  }

  Response scan_first(const Request &, Call &call) {
    ScanRequest request;
    std::string error;
    ValueType type = ValueType::I32;
    if (!find_field(call.body, "type")) return bad_request("type is required");
    if (!type_field(call.body, type, error)) return bad_request(error);
    if (!parse_scan_request(call.body, true, type, request, error)) return bad_request(error);
    std::lock_guard<std::mutex> lock(call.session->mutex);
    return start_scan(*call.session, true, request);
  }

  Response scan_next(const Request &, Call &call) {
    Session &session = *call.session;
    std::lock_guard<std::mutex> lock(session.mutex);
    if (!session.scanned) return http::error_response(409, "no first scan to narrow");
    ScanRequest request;
    std::string error;
    if (!parse_scan_request(call.body, false, session.scan_type, request, error))
      return bad_request(error);
    request.alignment = session.scan_alignment;
    return start_scan(session, false, request);
  }

  Response scan_status(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    return json_response(scan_json(*call.session));
  }

  Response scan_cancel(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    Job &job = call.session->scan_job;
    cancel_job(job);
    return json_response(job_json(job));
  }

  Response scan_reset(const Request &, Call &call) {
    Session &session = *call.session;
    std::lock_guard<std::mutex> lock(session.mutex);
    if (job_running(session.scan_job))
      return http::error_response(409, "the scan is running: cancel it first");
    session.scan->reset();
    session.scan_job = Job();
    session.scanned = false;
    return json_response(job_json(session.scan_job));
  }

  Response scan_undo(const Request &, Call &call) {
    Session &session = *call.session;
    std::lock_guard<std::mutex> lock(session.mutex);
    if (job_running(session.scan_job))
      return http::error_response(409, "the scan is running: cancel it first");
    if (!session.scanned || !session.scan->undo()) return http::error_response(409, "nothing to undo");
    session.scan_job.state = Job::State::Done;
    session.scan_job.progress = 1;
    session.scan_job.error.clear();
    session.scan_job.count = session.scan->count();
    session.scan_job.truncated = session.scan->truncated();
    session.scan_job.elapsed_ms = 0;
    return json_response(scan_json(session));
  }

  bool parse_page(const Value &query, uint64_t &offset, uint64_t &limit, std::string &error) {
    offset = 0;
    limit = options.default_page;
    if (!u64_field(query, "offset", false, offset, error) ||
        !u64_field(query, "limit", false, limit, error))
      return false;
    limit = std::min<uint64_t>(limit, options.max_page);
    return true;
  }

  Response scan_results(const Request &, Call &call) {
    Session &session = *call.session;
    uint64_t offset = 0;
    uint64_t limit = 0;
    std::string error;
    if (!parse_page(call.query, offset, limit, error)) return bad_request(error);
    std::lock_guard<std::mutex> lock(session.mutex);
    if (job_running(session.scan_job)) return http::error_response(409, "the scan is running");
    Value items = Value::array();
    uint64_t count = 0;
    if (session.scanned) {
      count = session.scan->count();
      const ValueType type = session.scan_type;
      std::vector<ScanHit> hits = session.scan->results(offset, static_cast<size_t>(limit));
      if (hits.size() > limit) hits.resize(static_cast<size_t>(limit));
      const ModuleMap &module_map = cached_modules(session);
      for (const ScanHit &hit : hits) {
        const size_t size = hit.previous.empty() ? value_size(type) : hit.previous.size();
        Value item = Value::object();
        item.set("address", hex_address(hit.address));
        item.set("value", live_value(*session.memory, hit.address, type, size));
        item.set("previous", hit.previous.empty()
                                 ? Value()
                                 : decode_value(type, hit.previous.data(), hit.previous.size()));
        set_module(item, module_map, hit.address);
        items.push(std::move(item));
      }
    }
    Value out = Value::object();
    out.set("count", count);
    out.set("offset", offset);
    out.set("items", std::move(items));
    return json_response(out);
  }

  bool parse_window_fields(const Value &body, Address &address, uint32_t &size, std::string &error) {
    uint64_t wide = 0;
    if (!u64_field(body, "address", true, address, error) ||
        !u64_field(body, "size", true, wide, error))
      return false;
    if (wide < 1 || wide > options.max_read_bytes) {
      error = "size: 1 to " + std::to_string(options.max_read_bytes);
      return false;
    }
    if (address + wide < address) {
      error = "address: the range runs past the end of the address space";
      return false;
    }
    size = static_cast<uint32_t>(wide);
    return true;
  }

  Response read(const Request &, Call &call) {
    Address address = 0;
    uint32_t size = 0;
    std::string error;
    if (!parse_window_fields(call.body, address, size, error)) return bad_request(error);
    std::lock_guard<std::mutex> lock(call.session->mutex);
    MemoryWindow window = call.session->view->read(address, size);
    clamp_window(window, nullptr, size);
    Value out = Value::object();
    out.set("address", hex_address(address));
    out.set("hex", hex_bytes(window.bytes.data(), window.bytes.size()));
    out.set("readable", ranges_json(window.readable));
    return json_response(out);
  }

  Response write(const Request &, Call &call) {
    Address address = 0;
    std::string error;
    if (!u64_field(call.body, "address", true, address, error)) return bad_request(error);
    std::vector<uint8_t> bytes;
    const Value *hex = find_field(call.body, "hex");
    const Value *type_value = find_field(call.body, "type");
    const Value *value = find_field(call.body, "value");
    if (hex && (type_value || value))
      return bad_request("give hex, or type and value, not both");
    if (hex) {
      if (!hex->is_string() || !parse_hex_bytes(hex->text(), bytes))
        return bad_request("hex: not a hex string");
    } else {
      ValueType type = ValueType::I32;
      if (!type_value || !value) return bad_request("give hex, or type and value");
      if (!type_field(call.body, type, error)) return bad_request(error);
      if (!encode_value(type, *value, bytes, nullptr, error)) return bad_request(error);
    }
    if (bytes.size() > options.max_write_bytes) return bad_request("too many bytes in one write");
    if (address + bytes.size() < address)
      return bad_request("address: the range runs past the end of the address space");
    if (!call.session->memory->write(address, bytes.data(), bytes.size()))
      return http::error_response(422, "the memory cannot be written there");
    Value out = Value::object();
    out.set("written", static_cast<uint64_t>(bytes.size()));
    return json_response(out);
  }

  bool parse_entry(const Value &item, TableEntry &out, std::string &error) {
    if (!item.is_object()) {
      error = "not an object";
      return false;
    }
    if (!string_field(item, "label", false, out.label, error)) return false;
    if (out.label.size() > kMaxLabelBytes) {
      error = "label: too long";
      return false;
    }
    if (!find_field(item, "type")) {
      error = "type is required";
      return false;
    }
    if (!type_field(item, out.type, error)) return false;
    if (find_field(item, "freezeMode")) {
      std::string mode;
      if (!string_field(item, "freezeMode", false, mode, error)) return false;
      if (!parse_freeze_mode(mode, out.freeze_mode)) {
        error = "freezeMode: one of exact, never_decrease, never_increase";
        return false;
      }
    }
    const Value *pointer = find_field(item, "pointer");
    const Value *address = find_field(item, "address");
    if ((!pointer) == (!address)) {
      error = "give address or pointer, one of them";
      return false;
    }
    if (pointer) {
      const Value *offsets = pointer->is_object() ? find_field(*pointer, "offsets") : nullptr;
      if (!offsets || !offsets->is_array() || offsets->items().size() > kMaxPointerOffsets ||
          !string_field(*pointer, "module", false, out.module, error) ||
          out.module.size() > kMaxLabelBytes || (offsets->items().empty() && out.module.empty()) ||
          !u64_field(*pointer, "base", true, out.base, error)) {
        error = "pointer: {module?, base, offsets: [1 to 16 numbers; none allowed with a module]}";
        return false;
      }
      for (const Value &offset : offsets->items()) {
        int64_t number = 0;
        if (!parse_i64(offset, number)) {
          error = "pointer: an offset is not a number";
          return false;
        }
        out.offsets.push_back(number);
      }
      out.has_pointer = true;
    } else if (!u64_field(item, "address", true, out.address, error)) {
      return false;
    }
    return parse_length_field(item, out.type, kDefaultEntryLength, out.length, error);
  }

  bool parse_length_field(const Value &item, ValueType type, uint32_t fallback, uint32_t &out,
                          std::string &error) {
    out = 0;
    if (value_size(type) != 0) return true;
    uint64_t length = fallback;
    if (!u64_field(item, "length", false, length, error)) return false;
    if (length < 1 || length > options.max_entry_length) {
      error = "length: 1 to " + std::to_string(options.max_entry_length);
      return false;
    }
    if (type == ValueType::Utf16 && (length & 1) != 0) {
      error = "length: even for utf16";
      return false;
    }
    out = static_cast<uint32_t>(length);
    return true;
  }

  static bool find_entry(TableService &table, uint64_t id, TableEntry &out) {
    for (TableEntry &entry : table.list()) {
      if (entry.id == id) {
        out = std::move(entry);
        return true;
      }
    }
    return false;
  }

  Response table_list(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    Value out = Value::array();
    for (const TableEntry &entry : call.session->table->list())
      out.push(entry_json(*call.session->memory, cached_modules(*call.session), entry));
    return json_response(out);
  }

  Response table_add(const Request &, Call &call) {
    TableEntry entry;
    std::string error;
    if (!parse_entry(call.body, entry, error)) return bad_request(error);
    std::lock_guard<std::mutex> lock(call.session->mutex);
    const uint64_t id = call.session->table->add(entry, error);
    if (!id || !find_entry(*call.session->table, id, entry))
      return bad_request(error.empty() ? "the table did not take the entry" : error);
    return json_response(
        entry_json(*call.session->memory, cached_modules(*call.session), entry));
  }

  static bool entry_id(const Request &request, uint64_t &id) {
    const std::string *text = request.param("id");
    return text && parse_u64(Value(*text), id) && id != 0;
  }

  Response table_patch(const Request &request, Call &call) {
    Session &session = *call.session;
    uint64_t id = 0;
    if (!entry_id(request, id)) return bad_request("id: not an entry id");
    std::lock_guard<std::mutex> lock(session.mutex);
    TableEntry entry;
    if (!find_entry(*session.table, id, entry))
      return http::error_response(404, "no such entry");

    TablePatch patch;
    std::string error;
    const Value &body = call.body;
    if (find_field(body, "label")) {
      std::string label;
      if (!string_field(body, "label", true, label, error)) return bad_request(error);
      if (label.size() > kMaxLabelBytes) return bad_request("label: too long");
      patch.label = std::move(label);
    }
    ValueType type = entry.type;
    if (!type_field(body, type, error)) return bad_request(error);
    uint32_t length = 0;
    if (!parse_length_field(body, type, entry.length ? entry.length : kDefaultEntryLength, length,
                            error))
      return bad_request(error);
    if (type != entry.type) patch.type = type;
    if (length != entry.length) patch.length = length;
    if (find_field(body, "freezeMode")) {
      std::string mode_text;
      api::FreezeMode mode = entry.freeze_mode;
      if (!string_field(body, "freezeMode", false, mode_text, error)) return bad_request(error);
      if (!parse_freeze_mode(mode_text, mode))
        return bad_request("freezeMode: one of exact, never_decrease, never_increase");
      if (mode != entry.freeze_mode) patch.freeze_mode = mode;
    }
    bool frozen = entry.frozen;
    const bool has_frozen = find_field(body, "frozen") != nullptr;
    if (has_frozen) {
      if (!bool_field(body, "frozen", frozen, error)) return bad_request(error);
      if (frozen != entry.frozen) patch.frozen = frozen;
    }
    std::vector<uint8_t> value;
    std::vector<uint8_t> frozen_value;
    const Value *new_value = find_field(body, "value");
    const Value *new_frozen = find_field(body, "frozenValue");
    if (new_value) {
      if (!encode_value(type, *new_value, value, nullptr, error)) return bad_request(error);
      if (!fit_table_value(type, length, value, "value", error)) return bad_request(error);
    }
    if (new_frozen) {
      if (!encode_value(type, *new_frozen, frozen_value, nullptr, error))
        return bad_request("frozenValue" + error.substr(5));
      if (!fit_table_value(type, length, frozen_value, "frozenValue", error))
        return bad_request(error);
    }
    if (!patch.label && !patch.type && !patch.length && !has_frozen && !new_value && !new_frozen &&
        !find_field(body, "freezeMode"))
      return bad_request(
          "nothing to change: label, type, length, value, frozen, frozenValue, freezeMode");
    if (new_value && !entry.resolved)
      return http::error_response(409, "the pointer path does not lead anywhere now");

    const bool refreeze = frozen && (!entry.frozen || patch.type || patch.length || new_value);
    if (new_frozen) {
      patch.frozen_value = frozen_value;
    } else if (refreeze && new_value) {
      patch.frozen_value = value;
    } else if (refreeze) {
      std::vector<uint8_t> current(entry_byte_size(type, length));
      if (!entry.resolved || !session.memory->read(entry.address, current.data(), current.size()))
        return http::error_response(422, "the value to freeze cannot be read: give frozenValue");
      patch.frozen_value = std::move(current);
    }
    if (new_value && !session.memory->write(entry.address, value.data(), value.size()))
      return http::error_response(422, "the memory cannot be written there");
    if (!session.table->update(id, patch)) return http::error_response(404, "no such entry");
    if (!find_entry(*session.table, id, entry)) return http::error_response(404, "no such entry");
    return json_response(entry_json(*session.memory, cached_modules(session), entry));
  }

  Response table_remove(const Request &request, Call &call) {
    uint64_t id = 0;
    if (!entry_id(request, id)) return bad_request("id: not an entry id");
    std::lock_guard<std::mutex> lock(call.session->mutex);
    if (!call.session->table->remove(id)) return http::error_response(404, "no such entry");
    Value out = Value::object();
    out.set("deleted", id);
    return json_response(out);
  }

  Response table_export(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    Value entries = Value::array();
    for (const TableEntry &entry : call.session->table->list()) {
      Value item = Value::object();
      item.set("label", entry.label);
      if (entry.has_pointer) item.set("pointer", pointer_json(entry));
      else item.set("address", hex_address(entry.address));
      item.set("type", type_name(entry.type));
      if (value_size(entry.type) == 0) item.set("length", static_cast<uint64_t>(entry.length));
      entries.push(std::move(item));
    }
    Value out = Value::object();
    out.set("version", 1);
    out.set("entries", std::move(entries));
    return json_response(out);
  }

  Response table_import(const Request &, Call &call) {
    const Value *list = find_field(call.body, "entries");
    if (!list || !list->is_array()) return bad_request("entries: not an array");
    std::vector<TableEntry> entries;
    std::string error;
    for (const Value &item : list->items()) {
      TableEntry entry;
      if (!parse_entry(item, entry, error))
        return bad_request("entries[" + std::to_string(entries.size()) + "]: " + error);
      entries.push_back(std::move(entry));
    }
    std::lock_guard<std::mutex> lock(call.session->mutex);
    std::vector<uint64_t> added;
    for (const TableEntry &entry : entries) {
      const uint64_t id = call.session->table->add(entry, error);
      if (!id) {
        for (const uint64_t earlier : added) call.session->table->remove(earlier);
        return bad_request("entries[" + std::to_string(added.size()) + "]: " +
                           (error.empty() ? "the table did not take the entry" : error) +
                           ": nothing was imported");
      }
      added.push_back(id);
    }
    Value out = Value::object();
    out.set("imported", static_cast<uint64_t>(added.size()));
    return json_response(out);
  }

  Response start_search(Session &session, const char *kind, Address target,
                        const RegionFilter &regions, std::function<JobResult(JobControl &)> work) {
    SearchService *search = session.search.get();
    std::lock_guard<std::mutex> lock(session.mutex);
    const std::string label = std::string("search ") + kind;
    const std::string detail = filter_text(regions);
    const bool started = session.start(
        session.search_job, label, detail,
        [search, work = std::move(work)](JobControl &control) {
          search->reset();
          return work(control);
        },
        [search](Job &job) {
          job.count = search->count();
          job.truncated = search->truncated();
        });
    if (!started) return http::error_response(409, "a scan or search is already running");
    session.search_kind = kind;
    session.search_target = target;
    return json_response(search_json(session));
  }

  static Value search_json(const Session &session) {
    Value out = job_json(session.search_job);
    if (!session.search_kind.empty()) out.set("kind", session.search_kind);
    return out;
  }

  Response search_pattern(const Request &, Call &call) {
    std::string text;
    std::string error;
    RegionFilter regions;
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
    if (!string_field(call.body, "pattern", true, text, error) ||
        !search_regions(call.body, regions, error))
      return bad_request(error);
    if (!parse_pattern(text, bytes, mask))
      return bad_request("pattern: hex byte pairs with ? as wildcards, such as \"48 8B ?? 05\"");
    if (bytes.size() > options.max_value_bytes) return bad_request("pattern: too long");
    SearchService *search = call.session->search.get();
    return start_search(*call.session, "pattern", 0, regions,
                        [search, bytes, mask, regions](JobControl &control) {
                          return search->pattern(bytes, mask, regions, control);
                        });
  }

  Response search_text(const Request &, Call &call) {
    std::string text;
    std::string encoding = "utf8";
    std::string error;
    RegionFilter regions;
    bool case_sensitive = true;
    if (!string_field(call.body, "text", true, text, error) ||
        !string_field(call.body, "encoding", false, encoding, error) ||
        !bool_field(call.body, "caseSensitive", case_sensitive, error) ||
        !search_regions(call.body, regions, error))
      return bad_request(error);
    if (text.empty() || text.size() > options.max_value_bytes)
      return bad_request("text: 1 to " + std::to_string(options.max_value_bytes) + " bytes");
    if (encoding != "utf8" && encoding != "utf16") return bad_request("encoding: utf8 or utf16");
    const bool utf16 = encoding == "utf16";
    SearchService *search = call.session->search.get();
    return start_search(*call.session, "text", 0, regions,
                        [search, text, utf16, case_sensitive, regions](JobControl &control) {
                          return search->text(text, utf16, case_sensitive, regions, control);
                        });
  }

  Response search_pointers(const Request &, Call &call) {
    Address target = 0;
    uint64_t max_offset = 4096;
    RegionFilter regions;
    std::string error;
    if (!u64_field(call.body, "target", true, target, error) ||
        !u64_field(call.body, "maxOffset", false, max_offset, error) ||
        !search_regions(call.body, regions, error))
      return bad_request(error);
    SearchService *search = call.session->search.get();
    return start_search(*call.session, "pointers", target, regions,
                        [search, target, max_offset, regions](JobControl &control) {
                          return search->pointers(target, max_offset, regions, control);
                        });
  }

  Response search_paths(const Request &, Call &call) {
    Address target = 0;
    uint64_t max_offset = 4096;
    uint64_t depth = 3;
    RegionFilter regions;
    std::string error;
    if (!u64_field(call.body, "target", true, target, error) ||
        !u64_field(call.body, "maxOffset", false, max_offset, error) ||
        !u64_field(call.body, "depth", false, depth, error) ||
        !search_regions(call.body, regions, error))
      return bad_request(error);
    if (depth < 1 || depth > 8) return bad_request("depth: 1 to 8");
    if (max_offset > 0x100000) return bad_request("maxOffset: at most 0x100000");
    SearchService *search = call.session->search.get();
    return start_search(*call.session, "paths", target, regions,
                        [search, target, max_offset, depth, regions](JobControl &control) {
                          return search->paths(target, max_offset, static_cast<int>(depth), regions,
                                               control);
                        });
  }

  static bool resolve_pointer_chain(MemoryAccess &memory, Address address,
                                    const std::vector<uint32_t> &offsets, Address &out) {
    for (const uint32_t offset : offsets) {
      Address pointer = 0;
      if (!memory.read(address, &pointer, sizeof(pointer))) return false;
      address = pointer + offset;
    }
    out = address;
    return true;
  }

  Response search_status(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    return json_response(search_json(*call.session));
  }

  Response search_cancel(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    cancel_job(call.session->search_job);
    return json_response(search_json(*call.session));
  }

  Response search_results(const Request &, Call &call) {
    Session &session = *call.session;
    uint64_t offset = 0;
    uint64_t limit = 0;
    std::string error;
    if (!parse_page(call.query, offset, limit, error)) return bad_request(error);
    std::lock_guard<std::mutex> lock(session.mutex);
    if (job_running(session.search_job))
      return http::error_response(409, "the search is running");
    Value items = Value::array();
    uint64_t count = 0;
    if (session.search_job.state != Job::State::Idle) {
      count = session.search->count();
      const bool pointers = session.search_kind == "pointers";
      const bool paths = session.search_kind == "paths";
      std::vector<SearchHit> hits = session.search->results(offset, static_cast<size_t>(limit));
      if (hits.size() > limit) hits.resize(static_cast<size_t>(limit));
      const ModuleMap &module_map = cached_modules(session);
      for (const SearchHit &hit : hits) {
        Value item = Value::object();
        item.set("address", hex_address(hit.address));
        set_module(item, module_map, hit.address);
        if (pointers) {
          item.set("value", hex_address(hit.value));
          item.set("offset", hex_offset(static_cast<int64_t>(session.search_target - hit.value)));
        }
        if (paths) {
          Value offsets = Value::array();
          for (const uint32_t step : hit.offsets) offsets.push(hex_offset(step));
          Value pointer = Value::object();
          pointer.set("module", hit.module);
          pointer.set("base", hex_address(hit.module_offset));
          pointer.set("offsets", std::move(offsets));
          item.set("pointer", std::move(pointer));
          Address now = 0;
          item.set("resolved", resolve_pointer_chain(*session.memory, hit.address, hit.offsets, now)
                                   ? Value(hex_address(now))
                                   : Value());
        }
        items.push(std::move(item));
      }
    }
    Value out = Value::object();
    out.set("count", count);
    out.set("offset", offset);
    out.set("items", std::move(items));
    return json_response(out);
  }

  Response view_inspect(const Request &, Call &call) {
    Address address = 0;
    std::string error;
    if (!u64_field(call.query, "address", true, address, error)) return bad_request(error);
    const uint32_t size =
        static_cast<uint32_t>(std::min<uint64_t>(kInspectBytes, UINT64_MAX - address));
    MemoryWindow window;
    std::string module;
    {
      std::lock_guard<std::mutex> lock(call.session->mutex);
      if (size != 0) window = call.session->view->read(address, size);
      module = module_relative(cached_modules(*call.session), address);
    }
    clamp_window(window, nullptr, size);
    size_t usable = 0;
    for (const ByteRange &range : window.readable) {
      if (range.offset == 0) usable = range.length;
    }
    const uint8_t *data = window.bytes.data();
    Value values = Value::object();
    for (int i = 0; i <= static_cast<int>(ValueType::F64); i++) {
      const ValueType type = static_cast<ValueType>(i);
      values.set(type_name(type), decode_value(type, data, usable));
    }
    uint64_t pointer = 0;
    if (usable >= sizeof(pointer)) std::memcpy(&pointer, data, sizeof(pointer));
    values.set("pointer", usable >= sizeof(pointer) ? Value(hex_address(pointer)) : Value());
    values.set("utf8", usable != 0 ? decode_value(ValueType::Utf8, data, usable) : Value());
    values.set("utf16", usable >= 2 ? decode_value(ValueType::Utf16, data, usable) : Value());
    Value out = Value::object();
    out.set("address", hex_address(address));
    if (!module.empty()) out.set("module", module);
    out.set("readable", static_cast<uint64_t>(usable));
    out.set("hex", hex_bytes(data, std::min<size_t>(usable, 16)));
    out.set("values", std::move(values));
    return json_response(out);
  }

  Response view_changes(const Request &, Call &call) {
    Address address = 0;
    uint32_t size = 0;
    std::string error;
    if (!parse_window_fields(call.query, address, size, error)) return bad_request(error);
    std::lock_guard<std::mutex> lock(call.session->mutex);
    WindowChanges changes = call.session->view->changes(address, size);
    clamp_window(changes.window, &changes.changed, size);
    Value out = Value::object();
    out.set("address", hex_address(address));
    out.set("first", changes.first);
    out.set("hex", hex_bytes(changes.window.bytes.data(), changes.window.bytes.size()));
    out.set("readable", ranges_json(changes.window.readable));
    out.set("changed", ranges_json(changes.changed));
    return json_response(out);
  }

  static Value dump_json(const Session &session) {
    Value out = job_json(session.dump_job);
    if (session.dump_job.state == Job::State::Idle) return out;
    out.set("start", hex_address(session.dump_start));
    out.set("end", hex_address(session.dump_end));
    out.set("size", session.dump_end - session.dump_start);
    out.set("file", session.dump_file);
    if (job_running(session.dump_job) || session.dump_job.state == Job::State::Done)
      out.set("path", session.dump_path);
    if (session.dump_job.state == Job::State::Done)
      out.set("unreadable", session.dump_unreadable);
    return out;
  }

  Response dump_start(const Request &, Call &call) {
    Session &session = *call.session;
    if (options.dump_dir.empty())
      return http::error_response(409, "memory dumps are not set up here");
    Address start = 0;
    Address end = 0;
    uint64_t size = 0;
    std::string error;
    std::string module;
    std::string label;
    if (!string_field(call.body, "module", false, module, error) ||
        !string_field(call.body, "label", false, label, error))
      return bad_request(error);
    std::lock_guard<std::mutex> lock(session.mutex);
    if (!module.empty()) {
      if (find_field(call.body, "start") || find_field(call.body, "end") ||
          find_field(call.body, "size"))
        return bad_request("give module, or start with end or size");
      const Module *found = find_module(cached_modules(session, true), module);
      if (!found) return http::error_response(404, "no such module");
      start = found->base;
      end = found->end;
      if (label.empty()) label = found->name;
    } else {
      const Value *end_value = find_field(call.body, "end");
      const Value *size_value = find_field(call.body, "size");
      if (!u64_field(call.body, "start", true, start, error) ||
          !u64_field(call.body, "end", false, end, error) ||
          !u64_field(call.body, "size", false, size, error))
        return bad_request(error);
      if ((!end_value) == (!size_value))
        return bad_request("give end or size, one of them");
      if (size_value) end = start + size;
    }
    if (end <= start)
      return bad_request("the range is empty or runs past the end of the address space");
    size = end - start;
    if (size > options.max_dump_bytes)
      return bad_request("at most " + format_megabytes(options.max_dump_bytes) + " in one dump");
    if (session.busy())
      return http::error_response(409, "a scan or search is already running");
    const size_t slash = options.dump_dir.rfind('/');
    if (slash != std::string::npos && slash > 0)
      mkdir(options.dump_dir.substr(0, slash).c_str(), 0777);
    mkdir(options.dump_dir.c_str(), 0777);
    struct statvfs disk {};
    if (statvfs(options.dump_dir.c_str(), &disk) != 0)
      return http::error_response(500, "the dump folder cannot be used");
    const uint64_t free_bytes = static_cast<uint64_t>(disk.f_bavail) * disk.f_frsize;
    if (free_bytes < size || free_bytes - size < options.dump_reserve_bytes)
      return http::error_response(409, "not enough free space: the dump takes " +
                                           format_megabytes(size) + " and " +
                                           format_megabytes(options.dump_reserve_bytes) +
                                           " must stay free");
    const std::string owner = session.process.title_id.empty()
                                  ? "pid" + std::to_string(session.process.pid)
                                  : session.process.title_id;
    session.dump_file = dump_file_name(owner, label, start, end);
    session.dump_path = options.dump_dir + "/" + session.dump_file;
    session.dump_start = start;
    session.dump_end = end;
    session.dump_unreadable = 0;
    MemoryAccess *memory = session.memory.get();
    const std::string path = session.dump_path;
    auto outcome = std::make_shared<DumpResult>();
    session.start(
        session.dump_job, "dump", hex_address(start) + "-" + hex_address(end),
        [memory, start, end, path, outcome](JobControl &control) {
          *outcome = dump_range(*memory, start, end, path, [&](uint64_t done) {
            control.report(static_cast<double>(done) / static_cast<double>(end - start), done);
            return !control.cancelled();
          });
          return JobResult{outcome->error.empty(), outcome->error};
        },
        [&session, outcome](Job &job) {
          job.count = outcome->written;
          session.dump_unreadable = outcome->unreadable;
        });
    return json_response(dump_json(session));
  }

  Response dump_status(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    return json_response(dump_json(*call.session));
  }

  Response dump_cancel(const Request &, Call &call) {
    std::lock_guard<std::mutex> lock(call.session->mutex);
    cancel_job(call.session->dump_job);
    return json_response(dump_json(*call.session));
  }
};

Server::Server(ProcessSource &processes, Backend &backend, ServerOptions options)
    : impl_(std::make_unique<Impl>(processes, backend, options)) {}

Server::~Server() {
  stop();
}

bool Server::start() {
  if (impl_->transport) return false;
  impl_->transport = std::make_unique<http::Server>(
      [impl = impl_.get()](const Request &request) { return impl->router.dispatch(request); },
      impl_->options.http);
  if (impl_->transport->start()) return true;
  impl_->transport.reset();
  return false;
}

void Server::stop() {
  impl_->transport.reset();
  std::vector<std::shared_ptr<Session>> sessions;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    sessions.swap(impl_->sessions);
  }
}

uint16_t Server::port() const {
  return impl_->transport ? impl_->transport->port() : 0;
}

Response Server::handle(const Request &request) {
  return impl_->router.dispatch(request);
}

}
