#include <gio/gio.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <variant>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

struct Json {
  using Array = std::vector<Json>;
  using Object = std::map<std::string, Json>;
  std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value = nullptr;
  const Json* get(const std::string& key) const {
    const auto* object = std::get_if<Object>(&value);
    if (!object) return nullptr;
    const auto it = object->find(key);
    return it == object->end() ? nullptr : &it->second;
  }
  std::string string(const std::string& fallback = {}) const {
    const auto* text = std::get_if<std::string>(&value);
    return text ? *text : fallback;
  }
  bool boolean(bool fallback = false) const {
    const auto* flag = std::get_if<bool>(&value);
    return flag ? *flag : fallback;
  }
};

class JsonParser {
 public:
  explicit JsonParser(const std::string& input) : input_(input) {}
  Json parse() {
    Json result = value();
    whitespace();
    if (pos_ != input_.size()) throw std::runtime_error("Invalid JSON response");
    return result;
  }
 private:
  const std::string& input_;
  size_t pos_ = 0;
  void whitespace() { while (pos_ < input_.size() && std::isspace(static_cast<unsigned char>(input_[pos_]))) ++pos_; }
  char take() { if (pos_ >= input_.size()) throw std::runtime_error("Unexpected end of JSON"); return input_[pos_++]; }
  bool consume(const char* word) {
    const std::string token(word);
    if (input_.compare(pos_, token.size(), token) != 0) return false;
    pos_ += token.size(); return true;
  }
  static void appendUnicode(std::string& out, guint32 codepoint) {
    char buffer[7] = {};
    const int length = g_unichar_to_utf8(codepoint, buffer);
    out.append(buffer, static_cast<size_t>(length));
  }
  guint32 hex4() {
    if (pos_ + 4 > input_.size()) throw std::runtime_error("Invalid JSON escape");
    guint32 result = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = input_[pos_++];
      result <<= 4;
      if (c >= '0' && c <= '9') result += c - '0';
      else if (c >= 'a' && c <= 'f') result += c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') result += c - 'A' + 10;
      else throw std::runtime_error("Invalid JSON escape");
    }
    return result;
  }
  std::string text() {
    if (take() != '"') throw std::runtime_error("Invalid JSON string");
    std::string out;
    while (pos_ < input_.size()) {
      const char c = take();
      if (c == '"') return out;
      if (c != '\\') { out.push_back(c); continue; }
      const char escaped = take();
      switch (escaped) {
        case '"': case '\\': case '/': out.push_back(escaped); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
          guint32 cp = hex4();
          if (cp >= 0xd800 && cp <= 0xdbff && input_.compare(pos_, 2, "\\u") == 0) {
            pos_ += 2;
            const guint32 low = hex4();
            if (low >= 0xdc00 && low <= 0xdfff) cp = 0x10000 + ((cp - 0xd800) << 10) + low - 0xdc00;
          }
          appendUnicode(out, cp);
          break;
        }
        default: throw std::runtime_error("Invalid JSON escape");
      }
    }
    throw std::runtime_error("Unterminated JSON string");
  }
  Json value() {
    whitespace();
    if (pos_ >= input_.size()) throw std::runtime_error("Empty JSON response");
    const char c = input_[pos_];
    if (c == '"') { Json j; j.value = text(); return j; }
    if (c == '{') {
      ++pos_; Json::Object obj; whitespace();
      if (pos_ < input_.size() && input_[pos_] == '}') { ++pos_; Json j; j.value = std::move(obj); return j; }
      while (true) {
        whitespace(); const std::string key = text(); whitespace();
        if (take() != ':') throw std::runtime_error("Invalid JSON object");
        obj.emplace(key, value()); whitespace();
        const char sep = take(); if (sep == '}') break; if (sep != ',') throw std::runtime_error("Invalid JSON object");
      }
      Json j; j.value = std::move(obj); return j;
    }
    if (c == '[') {
      ++pos_; Json::Array arr; whitespace();
      if (pos_ < input_.size() && input_[pos_] == ']') { ++pos_; Json j; j.value = std::move(arr); return j; }
      while (true) { arr.push_back(value()); whitespace(); const char sep = take(); if (sep == ']') break; if (sep != ',') throw std::runtime_error("Invalid JSON array"); }
      Json j; j.value = std::move(arr); return j;
    }
    if (consume("true")) { Json j; j.value = true; return j; }
    if (consume("false")) { Json j; j.value = false; return j; }
    if (consume("null")) return Json{};
    const size_t start = pos_;
    while (pos_ < input_.size() && (std::isdigit(static_cast<unsigned char>(input_[pos_])) || input_[pos_] == '-' || input_[pos_] == '+' || input_[pos_] == '.' || input_[pos_] == 'e' || input_[pos_] == 'E')) ++pos_;
    if (start == pos_) throw std::runtime_error("Invalid JSON value");
    Json j; j.value = std::stod(input_.substr(start, pos_ - start)); return j;
  }
};

static fs::path rootPath() {
  return fs::canonical("/proc/self/exe").parent_path().parent_path();
}

static std::string jsonQuote(const std::string& input) {
  std::ostringstream out; out << '"';
  for (unsigned char c : input) {
    switch (c) {
      case '"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\b': out << "\\b"; break;
      case '\f': out << "\\f"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default: if (c < 0x20) { char hex[7]; std::snprintf(hex, sizeof(hex), "\\u%04x", c); out << hex; } else out << static_cast<char>(c);
    }
  }
  out << '"'; return out.str();
}

static std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

static std::vector<std::string> mimeExtensions(const std::string& mime) {
  std::vector<std::string> extensions;
  std::ifstream globs("/usr/share/mime/globs2");
  std::string line;
  while (std::getline(globs, line)) {
    const size_t first = line.find(':');
    const size_t second = first == std::string::npos ? first : line.find(':', first + 1);
    if (second == std::string::npos || line.substr(first + 1, second - first - 1) != mime) continue;
    const std::string glob = line.substr(second + 1);
    if (glob.rfind("*.", 0) == 0 && glob.find_first_of("*?[]", 2) == std::string::npos) extensions.push_back(glob.substr(1));
  }
  std::sort(extensions.begin(), extensions.end());
  extensions.erase(std::unique(extensions.begin(), extensions.end()), extensions.end());
  return extensions;
}

static std::string filterJson(const gchar* name, GVariant* rules) {
  std::ostringstream out; out << "{\"name\":" << jsonQuote(name ? name : "") << ",\"rules\":[";
  bool firstRule = true;
  GVariantIter iter; g_variant_iter_init(&iter, rules);
  guint type = 0; const gchar* pattern = nullptr;
  while (g_variant_iter_next(&iter, "(u&s)", &type, &pattern)) {
    if (!firstRule) out << ',';
    firstRule = false;
    out << "{\"type\":" << type << ",\"pattern\":" << jsonQuote(pattern ? pattern : "");
    if (type == 1 && pattern) {
      const auto extensions = mimeExtensions(lower(pattern));
      out << ",\"extensions\":[";
      for (size_t i = 0; i < extensions.size(); ++i) { if (i) out << ','; out << jsonQuote(extensions[i]); }
      out << ']';
    }
    out << '}';
  }
  out << "]}"; return out.str();
}

static std::string filtersJson(GVariant* filters) {
  std::ostringstream out; out << '['; bool first = true;
  if (filters) {
    GVariantIter iter; g_variant_iter_init(&iter, filters);
    const gchar* name = nullptr; GVariant* rules = nullptr;
    while (g_variant_iter_next(&iter, "(&s@a(us))", &name, &rules)) {
      if (!first) out << ',';
      first = false;
      out << filterJson(name, rules); g_variant_unref(rules);
    }
  }
  out << ']'; return out.str();
}

static std::string oneFilterJson(GVariant* filter) {
  if (!filter) return "null";
  const gchar* name = nullptr; GVariant* rules = nullptr;
  g_variant_get(filter, "(&s@a(us))", &name, &rules);
  const std::string out = filterJson(name, rules); g_variant_unref(rules); return out;
}

static std::vector<std::string> getSaveFiles(GVariant* options) {
  std::vector<std::string> names;
  GVariant* files = g_variant_lookup_value(options, "files", nullptr);
  if (!files) return names;
  if (g_variant_is_of_type(files, G_VARIANT_TYPE("aay"))) {
    GVariantIter iter; g_variant_iter_init(&iter, files); GVariant* bytes = nullptr;
    while (g_variant_iter_next(&iter, "@ay", &bytes)) {
      gsize length = 0; const auto* data = static_cast<const char*>(g_variant_get_fixed_array(bytes, &length, 1));
      while (length && data[length - 1] == '\0') --length;
      names.emplace_back(data ? std::string(data, length) : std::string()); g_variant_unref(bytes);
    }
  } else if (g_variant_is_of_type(files, G_VARIANT_TYPE("as"))) {
    GVariantIter iter; g_variant_iter_init(&iter, files); const gchar* name = nullptr;
    while (g_variant_iter_next(&iter, "&s", &name)) names.emplace_back(name ? name : "");
  }
  g_variant_unref(files); return names;
}

static std::string http(const std::string& method, const std::string& target,
                        const std::string& body = {}, guint timeout = 15) {
  GSocketClient* client = g_socket_client_new(); g_socket_client_set_timeout(client, timeout);
  GError* error = nullptr;
  GSocketConnection* connection = g_socket_client_connect_to_host(client, "127.0.0.1", 8651, nullptr, &error);
  if (!connection) {
    const std::string message = error ? error->message : "could not connect to TMF server";
    g_clear_error(&error); g_object_unref(client); throw std::runtime_error(message);
  }
  g_socket_set_timeout(g_socket_connection_get_socket(connection), timeout);
  std::ostringstream request;
  request << method << ' ' << target << " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n";
  if (!body.empty()) request << "Content-Type: application/json\r\nContent-Length: " << body.size() << "\r\n";
  request << "\r\n" << body;
  const std::string requestText = request.str();
  gsize written = 0;
  if (!g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(connection)), requestText.data(), requestText.size(), &written, nullptr, &error)) {
    const std::string message = error ? error->message : "could not send request";
    g_clear_error(&error); g_object_unref(connection); g_object_unref(client); throw std::runtime_error(message);
  }
  std::string response; char buffer[8192];
  GInputStream* input = g_io_stream_get_input_stream(G_IO_STREAM(connection));
  while (true) {
    const gssize count = g_input_stream_read(input, buffer, sizeof(buffer), nullptr, &error);
    if (count < 0) { const std::string message = error ? error->message : "could not read response"; g_clear_error(&error); g_object_unref(connection); g_object_unref(client); throw std::runtime_error(message); }
    if (count == 0) break;
    response.append(buffer, static_cast<size_t>(count));
  }
  g_object_unref(connection); g_object_unref(client);
  const size_t headerEnd = response.find("\r\n\r\n");
  if (headerEnd == std::string::npos) throw std::runtime_error("Invalid response from TMF server");
  const size_t lineEnd = response.find("\r\n");
  const std::string statusLine = response.substr(0, lineEnd);
  const int status = lineEnd == std::string::npos ? 0 : std::atoi(statusLine.c_str() + statusLine.find(' ') + 1);
  const std::string payload = response.substr(headerEnd + 4);
  if (status < 200 || status >= 300) {
    try {
      const Json parsed = JsonParser(payload).parse();
      const Json* errorObject = parsed.get("error");
      const Json* message = errorObject ? errorObject->get("message") : nullptr;
      throw std::runtime_error(message ? message->string("TMF request failed") : "TMF request failed");
    } catch (const std::runtime_error& e) { if (std::string(e.what()) != "Invalid JSON response" && std::string(e.what()) != "Unexpected end of JSON") throw; }
    throw std::runtime_error("TMF server returned HTTP " + std::to_string(status));
  }
  return payload;
}

static Json requestJson(const std::string& method, const std::string& target,
                        const std::string& body = {}, guint timeout = 15) {
  return JsonParser(http(method, target, body, timeout)).parse();
}

static std::vector<std::string> procArgs(pid_t pid) {
  std::ifstream file("/proc/" + std::to_string(pid) + "/cmdline", std::ios::binary);
  std::string raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::vector<std::string> args; size_t start = 0;
  while (start < raw.size()) { const size_t end = raw.find('\0', start); args.push_back(raw.substr(start, end == std::string::npos ? end : end - start)); if (end == std::string::npos) break; start = end + 1; }
  return args;
}

static std::vector<pid_t> processIds() {
  std::vector<pid_t> ids; DIR* dir = opendir("/proc"); if (!dir) return ids;
  while (dirent* entry = readdir(dir)) {
    if (!std::isdigit(static_cast<unsigned char>(entry->d_name[0]))) continue;
    char* end = nullptr; const long pid = std::strtol(entry->d_name, &end, 10);
    if (end && *end == '\0' && pid > 1) ids.push_back(static_cast<pid_t>(pid));
  }
  closedir(dir); return ids;
}

static std::vector<pid_t> findAppPids() {
  const fs::path binary = rootPath() / "tmf"; std::vector<pid_t> out;
  for (pid_t pid : processIds()) {
    std::error_code ec; const fs::path exe = fs::read_symlink("/proc/" + std::to_string(pid) + "/exe", ec);
    if (ec || exe != binary) continue;
    const auto args = procArgs(pid);
    if (std::none_of(args.begin(), args.end(), [](const auto& arg) { return arg.rfind("--type=", 0) == 0; })) out.push_back(pid);
  }
  return out;
}

static std::vector<pid_t> findServerPids() {
  const std::string script = (rootPath() / "src/index.js").string(); std::vector<pid_t> out;
  for (pid_t pid : processIds()) {
    const auto args = procArgs(pid);
    if (args.size() >= 2 && args[1] == script) out.push_back(pid);
  }
  return out;
}

static bool processExists(pid_t pid) { return access(("/proc/" + std::to_string(pid)).c_str(), F_OK) == 0; }

static void spawnProcess(const std::vector<std::string>& args, const fs::path& cwd,
                         const fs::path& logPath = {}) {
  GError* error = nullptr;
  GSubprocessLauncher* launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
  g_subprocess_launcher_set_cwd(launcher, cwd.c_str());
  g_subprocess_launcher_set_stdin_file_path(launcher, "/dev/null");
  if (!logPath.empty()) {
    const int fd = open(logPath.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0600);
    if (fd >= 0) { g_subprocess_launcher_take_stdout_fd(launcher, dup(fd)); g_subprocess_launcher_take_stderr_fd(launcher, dup(fd)); close(fd); }
  } else {
    g_subprocess_launcher_set_flags(launcher, static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
  }
  std::vector<const gchar*> argv; for (const auto& arg : args) argv.push_back(arg.c_str()); argv.push_back(nullptr);
  GSubprocess* child = g_subprocess_launcher_spawnv(launcher, argv.data(), &error);
  g_object_unref(launcher);
  if (!child) { const std::string message = error ? error->message : "could not start process"; g_clear_error(&error); throw std::runtime_error(message); }
  g_object_unref(child);
}

static std::string readBuildId() {
  std::ifstream file(rootPath() / "build-id"); std::string id; std::getline(file, id); return id;
}

static bool serverMatchesBuild() {
  try {
    const Json health = requestJson("GET", "/api/health", {}, 1);
    const Json* ok = health.get("ok"); const Json* build = health.get("buildId");
    return ok && ok->boolean() && build && build->string() == readBuildId();
  } catch (...) { return false; }
}

static void ensureServer() {
  try { if (serverMatchesBuild()) return; } catch (...) {}
  Json health; bool hasHealth = false;
  try { health = requestJson("GET", "/api/health", {}, 1); hasHealth = true; } catch (...) {}
  auto pids = findServerPids();
  if (hasHealth) {
    if (pids.empty()) throw std::runtime_error("The TMF port is used by a different server");
    for (pid_t pid : pids) kill(pid, SIGTERM);
    for (int i = 0; i < 50; ++i) {
      if (std::none_of(pids.begin(), pids.end(), processExists)) break;
      g_usleep(100000);
    }
    for (pid_t pid : pids) if (processExists(pid)) kill(pid, SIGKILL);
  }
  const fs::path root = rootPath();
  const fs::path log = fs::path(g_get_user_cache_dir()) / "tmf/server.log";
  fs::create_directories(log.parent_path());
  spawnProcess({"node", (root / "src/index.js").string()}, root, log);
  for (int i = 0; i < 120; ++i) { if (serverMatchesBuild()) return; g_usleep(250000); }
  throw std::runtime_error("TMF server did not start with the current build");
}

static bool isMainApp(pid_t pid) {
  std::error_code ec;
  return fs::read_symlink("/proc/" + std::to_string(pid) + "/exe", ec) == rootPath() / "tmf" && !ec;
}

static pid_t launchAppWindow() {
  const auto before = findAppPids();
  const fs::path binary = rootPath() / "tmf";
  spawnProcess({binary.string()}, rootPath());
  for (int i = 0; i < 120; ++i) {
    const auto after = findAppPids();
    for (pid_t pid : after) if (std::find(before.begin(), before.end(), pid) == before.end()) return pid;
    g_usleep(250000);
  }
  throw std::runtime_error("TMF did not open a new chooser window");
}

static void completeCancelled(const std::string& id) {
  try { requestJson("POST", "/api/chooser/complete", "{\"id\":" + jsonQuote(id) + ",\"cancelled\":true}", 2); } catch (...) {}
}

static gboolean closeApp(gpointer data) {
  const pid_t pid = *static_cast<pid_t*>(data); delete static_cast<pid_t*>(data);
  if (isMainApp(pid)) kill(pid, SIGTERM);
  return G_SOURCE_REMOVE;
}

static std::string uriForPath(const std::string& path) {
  GError* error = nullptr; gchar* uri = g_filename_to_uri(path.c_str(), nullptr, &error);
  if (!uri) { const std::string message = error ? error->message : "Invalid file path"; g_clear_error(&error); throw std::runtime_error(message); }
  std::string result(uri); g_free(uri); return result;
}

static void addCurrentFilter(GVariantBuilder* results, const Json* filter) {
  if (!filter) return;
  const std::string name = filter->get("name") ? filter->get("name")->string() : std::string();
  const Json* rules = filter->get("rules");
  GVariantBuilder ruleBuilder; g_variant_builder_init(&ruleBuilder, G_VARIANT_TYPE("a(us)"));
  if (rules) if (const auto* array = std::get_if<Json::Array>(&rules->value)) {
    for (const Json& rule : *array) {
      const Json* type = rule.get("type"); const Json* pattern = rule.get("pattern");
      if (type && pattern) g_variant_builder_add(&ruleBuilder, "(us)", static_cast<guint>(std::get_if<double>(&type->value) ? *std::get_if<double>(&type->value) : 0), pattern->string().c_str());
    }
  }
  g_variant_builder_add(results, "{sv}", "current_filter", g_variant_new("(s@a(us))", name.c_str(), g_variant_builder_end(&ruleBuilder)));
}

struct ChooserCall {
  std::string key;
  std::vector<GDBusMethodInvocation*> invocations;
};

static std::mutex chooserCallsMutex;
static std::map<std::string, std::shared_ptr<ChooserCall>> chooserCalls;

static void replyChooserCall(const std::shared_ptr<ChooserCall>& call, GVariant* result,
                             const char* error = nullptr) {
  // Drain every duplicate with the same result, then allow a new selection.
  std::lock_guard<std::mutex> lock(chooserCallsMutex);
  if (result) g_variant_ref_sink(result);
  for (auto* invocation : call->invocations) {
    if (error) g_dbus_method_invocation_return_dbus_error(invocation, "org.freedesktop.impl.portal.Error.Failed", error);
    else g_dbus_method_invocation_return_value(invocation, result);
    g_object_unref(invocation);
  }
  if (result) g_variant_unref(result);
  chooserCalls.erase(call->key);
}

static void processChooserCall(const std::string& methodName, GVariant* parameters,
                              const std::shared_ptr<ChooserCall>& call) {
  const char* method = methodName.c_str();
  std::string requestId;
  try {
    const gchar *handle = nullptr, *appId = nullptr, *parent = nullptr, *title = nullptr;
    GVariant* options = nullptr;
    g_variant_get(parameters, "(&o&s&s&s@a{sv})", &handle, &appId, &parent, &title, &options);
    (void)handle; (void)appId; (void)parent;
    const std::string mode = std::string(method) == "SaveFiles" ? "savefiles" : std::string(method) == "SaveFile" ? "save" : "open";
    gboolean multiple = FALSE, directory = FALSE;
    g_variant_lookup(options, "multiple", "b", &multiple);
    g_variant_lookup(options, "directory", "b", &directory);
    const gchar* currentNameValue = ""; g_variant_lookup(options, "current_name", "&s", &currentNameValue);
    const std::string currentName = currentNameValue;
    const std::string requestTitle = title ? title : "";
    GVariant* filters = g_variant_lookup_value(options, "filters", G_VARIANT_TYPE("a(sa(us))"));
    GVariant* currentFilter = g_variant_lookup_value(options, "current_filter", G_VARIANT_TYPE("(sa(us))"));
    const std::string filtersText = filtersJson(filters);
    const std::string currentFilterText = oneFilterJson(currentFilter);
    const auto saveFiles = std::string(method) == "SaveFiles" ? getSaveFiles(options) : std::vector<std::string>{};
    if (filters) g_variant_unref(filters);
    if (currentFilter) g_variant_unref(currentFilter);
    g_variant_unref(options);

    ensureServer();
    const fs::path downloads = fs::path(g_get_home_dir()) / "Downloads";
    std::ostringstream payload;
    payload << "{\"mode\":" << jsonQuote(mode) << ",\"title\":" << jsonQuote(requestTitle)
            << ",\"multiple\":" << (multiple ? "true" : "false") << ",\"directory\":" << (directory ? "true" : "false")
            << ",\"currentFolder\":" << jsonQuote(downloads.string()) << ",\"currentName\":" << jsonQuote(currentName)
            << ",\"filters\":" << filtersText << ",\"currentFilter\":" << currentFilterText << ",\"separateWindow\":true}";
    Json created = requestJson("POST", "/api/chooser/request", payload.str(), 10);
    const Json* id = created.get("id"); if (!id || id->string().empty()) throw std::runtime_error("TMF did not create a file request");
    requestId = id->string();
    pid_t appPid = -1;
    try { appPid = launchAppWindow(); }
    catch (...) { completeCancelled(requestId); throw; }
    bool claimed = false;
    for (int i = 0; i < 120; ++i) {
      const Json state = requestJson("GET", "/api/chooser/window-claimed?id=" + requestId, {}, 2);
      const Json* value = state.get("claimed");
      if (value && value->boolean()) { claimed = true; break; }
      g_usleep(100000);
    }
    if (!claimed) { kill(appPid, SIGTERM); completeCancelled(requestId); throw std::runtime_error("TMF chooser window did not claim its file request"); }

    std::atomic<bool> watching{true};
    std::thread watcher([&]() {
      while (watching.load()) {
        if (!isMainApp(appPid)) { completeCancelled(requestId); return; }
        g_usleep(200000);
      }
    });
    Json result;
    try { result = requestJson("GET", "/api/chooser/wait?id=" + requestId, {}, 610); }
    catch (...) { watching.store(false); watcher.join(); throw; }
    watching.store(false); watcher.join();

    const bool cancelled = result.get("cancelled") && result.get("cancelled")->boolean();
    std::vector<std::string> paths;
    if (!cancelled) {
      const Json* value = result.get("paths");
      if (value) if (const auto* array = std::get_if<Json::Array>(&value->value)) for (const auto& item : *array) paths.push_back(item.string());
    }
    if (mode == "savefiles" && !paths.empty()) for (auto& path : paths) for (const auto& name : saveFiles) path = (fs::path(path) / name).string();

    const guint response = !cancelled && !paths.empty() ? 0 : 1;
    GVariantBuilder values; g_variant_builder_init(&values, G_VARIANT_TYPE("a{sv}"));
    if (response == 0) {
      GVariantBuilder uris; g_variant_builder_init(&uris, G_VARIANT_TYPE("as"));
      for (const auto& path : paths) { const std::string uri = uriForPath(path); g_variant_builder_add(&uris, "s", uri.c_str()); }
      g_variant_builder_add(&values, "{sv}", "uris", g_variant_builder_end(&uris));
      if (std::string(method) == "OpenFile") g_variant_builder_add(&values, "{sv}", "writable", g_variant_new_boolean(FALSE));
      if (const Json* selected = result.get("currentFilter")) addCurrentFilter(&values, selected);
    }
    replyChooserCall(call, g_variant_new("(u@a{sv})", response, g_variant_builder_end(&values)));
    if (response == 0) g_timeout_add(500, closeApp, new pid_t(appPid));
  } catch (const std::exception& error) {
    if (!requestId.empty()) completeCancelled(requestId);
    replyChooserCall(call, nullptr, error.what());
  }
}

static void portalMethod(GDBusConnection*, const gchar* sender, const gchar*, const gchar*, const gchar* method,
                         GVariant* parameters, GDBusMethodInvocation* invocation, gpointer) {
  // Return to the main loop immediately so repeated clicks are coalesced while
  // the chooser is open instead of being queued until it closes.
  GVariant* app = g_variant_get_child_value(parameters, 1);
  GVariant* parent = g_variant_get_child_value(parameters, 2);
  const std::string key = std::string(sender ? sender : "") + "\n" +
      g_variant_get_string(app, nullptr) + "\n" + g_variant_get_string(parent, nullptr) + "\n" + method;
  g_variant_unref(app);
  g_variant_unref(parent);
  std::shared_ptr<ChooserCall> call;
  {
    std::lock_guard<std::mutex> lock(chooserCallsMutex);
    auto found = chooserCalls.find(key);
    if (found != chooserCalls.end()) {
      found->second->invocations.push_back(static_cast<GDBusMethodInvocation*>(g_object_ref(invocation)));
      return;
    }
    if (!chooserCalls.empty()) {
      // Another app/window already owns the chooser. Cancel now; never queue it.
      GVariantBuilder values;
      g_variant_builder_init(&values, G_VARIANT_TYPE("a{sv}"));
      g_dbus_method_invocation_return_value(invocation,
          g_variant_new("(u@a{sv})", 1u, g_variant_builder_end(&values)));
      return;
    }
    call = std::make_shared<ChooserCall>();
    call->key = key;
    call->invocations.push_back(static_cast<GDBusMethodInvocation*>(g_object_ref(invocation)));
    chooserCalls.emplace(key, call);
  }
  GVariant* retained = g_variant_ref(parameters);
  std::thread([call, retained, methodName = std::string(method)]() {
    processChooserCall(methodName, retained, call);
    g_variant_unref(retained);
  }).detach();
}

static const gchar* introspectionXml =
  "<node><interface name='org.freedesktop.impl.portal.FileChooser'>"
  "<method name='OpenFile'><arg type='o' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='a{sv}' direction='in'/><arg type='u' direction='out'/><arg type='a{sv}' direction='out'/></method>"
  "<method name='SaveFile'><arg type='o' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='a{sv}' direction='in'/><arg type='u' direction='out'/><arg type='a{sv}' direction='out'/></method>"
  "<method name='SaveFiles'><arg type='o' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='a{sv}' direction='in'/><arg type='u' direction='out'/><arg type='a{sv}' direction='out'/></method>"
  "</interface></node>";

int main() {
  GError* error = nullptr;
  GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(introspectionXml, &error);
  if (!node) { g_printerr("TMF portal: %s\n", error ? error->message : "invalid D-Bus introspection"); g_clear_error(&error); return 1; }
  GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (!connection) { g_printerr("TMF portal: %s\n", error ? error->message : "cannot connect to session bus"); g_clear_error(&error); g_dbus_node_info_unref(node); return 1; }
  const GDBusInterfaceVTable vtable = { portalMethod, nullptr, nullptr, { nullptr } };
  const guint registration = g_dbus_connection_register_object(connection, "/org/freedesktop/portal/desktop", node->interfaces[0], &vtable, nullptr, nullptr, &error);
  if (!registration) { g_printerr("TMF portal: %s\n", error ? error->message : "cannot register portal object"); g_clear_error(&error); g_object_unref(connection); g_dbus_node_info_unref(node); return 1; }
  const guint owner = g_bus_own_name_on_connection(connection, "org.freedesktop.impl.portal.desktop.tmf", G_BUS_NAME_OWNER_FLAGS_NONE, nullptr, nullptr, nullptr, nullptr);
  GMainLoop* loop = g_main_loop_new(nullptr, FALSE); g_main_loop_run(loop);
  g_bus_unown_name(owner); g_main_loop_unref(loop);
  g_dbus_connection_unregister_object(connection, registration);
  g_object_unref(connection); g_dbus_node_info_unref(node); return 0;
}
