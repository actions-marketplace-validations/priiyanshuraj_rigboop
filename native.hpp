#pragma once
#include <json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <vector>
#include <cstring>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

namespace rb {
using J = nlohmann::json;
using std::string;
using std::to_string;
namespace fs = std::filesystem;
constexpr const char *version = "1.0.0";
constexpr const char *state = "observation.state";
constexpr const char *action = "action";

inline void need(bool ok, const string &what) {
    if (!ok) throw std::runtime_error(what);
}
inline void syscheck(bool ok, const string &what) {
    if (!ok) throw std::runtime_error(what + ": " + std::strerror(errno));
}
struct Fd {
    int fd;
    explicit Fd(int f) : fd(f) {}
    ~Fd() { if (fd >= 0) ::close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
};

inline J parse(const string &s) {
    std::vector<std::set<string>> keys;
    return J::parse(s, [&](int depth, J::parse_event_t ev, J &v) {
        need(depth <= 120, "JSON nesting too deep");
        if (ev == J::parse_event_t::object_start) keys.emplace_back();
        if (ev == J::parse_event_t::key)
            need(keys.back().insert(v.get<string>()).second, "Duplicate JSON key");
        if (ev == J::parse_event_t::object_end) keys.pop_back();
        return true;
    });
}
inline J read_json(const fs::path &path) {
    need(fs::is_regular_file(path) && fs::file_size(path) <= 64000000,
         "Expected a local JSON file up to 64 MB: " + path.string());
    std::ifstream input(path);
    need(bool(input), "Cannot open " + path.string());
    auto value = parse(string(std::istreambuf_iterator<char>(input), {}));
    need(value.is_object(), "Expected a JSON object in " + path.string());
    return value;
}
inline int integer(const J &n, int lo, int hi, const string &key) {
    need(n.is_number_integer() && n >= lo && n <= hi, "Invalid " + key);
    return n.get<int>();
}
inline void create_new(const fs::path &path, const string &text) {
    Fd out(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    syscheck(out.fd >= 0, "Cannot create " + path.string());
    size_t done = 0;
    while (done < text.size()) {
        auto sent = ::write(out.fd, text.data() + done, text.size() - done);
        if (sent < 0 && errno == EINTR) continue;
        syscheck(sent > 0, "File write failed");
        done += size_t(sent);
    }
    syscheck(::fsync(out.fd) == 0, "File sync failed");
}
struct Report {
    J data = {{"schema_version",1},{"version",version},{"engine","C++17"},{"checks",J::array()},{"issues",J::object()}};
    void checked(const string &id) { data["checks"].push_back(id); }
    bool ok() const { return data.at("issues").empty(); }
    void fail(const string &code, const string &why) {
        auto &it = data["issues"][code];
        if (it.is_null()) it = {{"count",0},{"examples",J::array()}};
        it["count"] = it["count"].get<uint64_t>() + 1;
        if (it["examples"].size() < 3) it["examples"].push_back(why);
    }
    void match(const string &code, const string &label, const J &expected, const J &actual) {
        if (expected != actual)
            fail(code,label + " expected " + expected.dump() + ", found " + actual.dump());
    }
};
} // namespace rb
