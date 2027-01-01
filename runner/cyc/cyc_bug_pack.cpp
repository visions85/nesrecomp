// cyc_bug_pack.cpp - a bug report's folder as one ZIP, without the player's name (cyc_bug_upload.h).
#include "cyc_bug_upload.h"

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

fs::path path_of(const std::string &utf8) { return fs::u8path(utf8); }
std::string text_of(const fs::path &p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }

bool is_sep(char c) { return c == '/' || c == '\\'; }
char fold(char c) {
#ifdef _WIN32
    if (c == '\\') return '/';
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
#endif
    return c;
}
// `what` stands at `at`; a doubled separator (a quoted path, "C:\\Users") counts as one. The length there, or 0.
size_t stands(const std::string &text, size_t at, const std::string &what) {
    size_t i = at;
    for (size_t k = 0; k < what.size(); ++k, ++i) {
        if (i >= text.size() || fold(text[i]) != fold(what[k])) return 0;
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '\\') ++i;
    }
    return i - at;
}
bool ends_name(const std::string &text, size_t at) {
    return at >= text.size() || is_sep(text[at]) || static_cast<unsigned char>(text[at]) <= ' ' || text[at] == '"' || text[at] == '\'';
}

std::string without_name(const std::string &text, std::string home) {
    while (!home.empty() && is_sep(home.back())) home.pop_back();
    const size_t cut = home.find_last_of("/\\");
    const std::string name = cut == std::string::npos ? "" : home.substr(cut + 1);
    if (name.empty()) return text;
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        size_t n = stands(text, i, home);
        if (n && ends_name(text, i + n)) { out += '~'; i += n; continue; }
        if (i && is_sep(text[i - 1]) && (n = stands(text, i, name)) != 0 && i + n < text.size() && is_sep(text[i + n])) {
            out += "user";
            i += n;
            continue;
        }
        out += text[i++];
    }
    return out;
}
std::string without_line(const std::string &text, const std::string &key) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size() - 1) + 1;
        if (text.compare(at, key.size(), key) != 0) out.append(text, at, end - at);
        at = end;
    }
    return out;
}
bool ends_with(const std::string &s, const char *tail) {
    const std::string t = tail;
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

std::string load(const fs::path &p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    const std::streamoff n = f ? static_cast<std::streamoff>(f.tellg()) : -1;
    if (n < 0 || n > (std::streamoff{256} << 20)) throw std::runtime_error("cannot read " + text_of(p.filename()));
    std::string s(static_cast<size_t>(n), '\0');
    f.seekg(0);
    if (n && !f.read(&s[0], n)) throw std::runtime_error("cannot read " + text_of(p.filename()));
    return s;
}

// A file as it is sent.
std::string clean(const std::string &name, std::string data, const std::string &home) {
    if (ends_with(name, ".cycreplay")) {        // its header is text; the rows after it stay as they are
        const size_t end = data.find("\nBEGIN\n");
        if (end == std::string::npos) return data;
        return without_name(data.substr(0, end), home) + data.substr(end);
    }
    if (!ends_with(name, ".txt") && !ends_with(name, ".ini") && !ends_with(name, ".toml")) return data;
    data = without_name(data, home);
    // the name on GitHub is in report.txt, as the player gave it for this report; the settings may still hold an older one
    return ends_with(name, ".ini") ? without_line(without_line(data, "PlayerName"), "BugReportGitHub") : data;
}

struct Entry { std::string name, packed; uint32_t crc = 0, size = 0; };

Entry pack(const std::string &name, const std::string &data) {
    Entry e;
    e.name = name;
    e.size = static_cast<uint32_t>(data.size());
    const Bytef *in = reinterpret_cast<const Bytef *>(data.data());
    e.crc = static_cast<uint32_t>(crc32(crc32(0, Z_NULL, 0), in, static_cast<uInt>(data.size())));
    z_stream z{};
    if (deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) throw std::runtime_error("cannot compress");
    e.packed.resize(deflateBound(&z, static_cast<uLong>(data.size())));
    z.next_in = const_cast<Bytef *>(in);
    z.avail_in = static_cast<uInt>(data.size());
    z.next_out = reinterpret_cast<Bytef *>(&e.packed[0]);
    z.avail_out = static_cast<uInt>(e.packed.size());
    const int r = deflate(&z, Z_FINISH);
    e.packed.resize(z.total_out);
    deflateEnd(&z);
    if (r != Z_STREAM_END) throw std::runtime_error("cannot compress");
    return e;
}

void le(std::string &s, uint32_t v, int bytes) { for (; bytes--; v >>= 8) s += static_cast<char>(v & 255); }

class Zip {
public:
    explicit Zip(const fs::path &p) : out_(p, std::ios::binary | std::ios::trunc) { if (!out_) throw std::runtime_error("cannot write the ZIP"); }
    static size_t cost(const Entry &e) { return e.packed.size() + 2 * e.name.size() + 30 + 46; }
    size_t size() const { return at_ + central_.size() + 22; }
    void put(const Entry &e) {
        std::string head;
        le(head, 0x04034b50, 4);
        fields(head, e);
        central_ += std::string("PK\x01\x02\x14\x00", 6);
        fields(central_, e);
        central_.append(10, '\0');             // comment, disk, attributes
        le(central_, static_cast<uint32_t>(at_), 4);
        central_ += e.name;
        head += e.name;
        write(head);
        write(e.packed);
        ++count_;
    }
    void close() {
        const uint32_t start = static_cast<uint32_t>(at_), size = static_cast<uint32_t>(central_.size());
        write(central_);
        std::string end;
        le(end, 0x06054b50, 4); le(end, 0, 4); le(end, count_, 2); le(end, count_, 2);
        le(end, size, 4); le(end, start, 4); le(end, 0, 2);
        write(end);
        out_.close();
        if (!out_) throw std::runtime_error("cannot write the ZIP");
    }

private:
    static void fields(std::string &s, const Entry &e) {
        le(s, 20, 2); le(s, 0x0800, 2); le(s, 8, 2);           // version, UTF-8 names, deflate
        le(s, 0, 2); le(s, 0x21, 2);                           // 1980-01-01: the same folder, the same bytes
        le(s, e.crc, 4); le(s, static_cast<uint32_t>(e.packed.size()), 4); le(s, e.size, 4);
        le(s, static_cast<uint32_t>(e.name.size()), 2); le(s, 0, 2);
    }
    void write(const std::string &s) {
        out_.write(s.data(), static_cast<std::streamsize>(s.size()));
        if (!out_) throw std::runtime_error("cannot write the ZIP");
        at_ += s.size();
    }
    std::ofstream out_;
    std::string central_;
    size_t at_ = 0;
    uint32_t count_ = 0;
};
}  // namespace

extern "C" bool cyc_bug_pack(const char *folder, const char *zip, const char *home, size_t most, char *err, size_t err_len) {
    try {
        const fs::path root = path_of(folder);
        const std::string who = home ? home : "";
        Zip out(path_of(zip));
        // what a report is not one without
        for (const char *name : {"report.txt", "screenshot.png", "now.cycstate", "config.ini"}) {
            const fs::path p = root / name;
            if (std::string(name) != "report.txt" && !fs::is_regular_file(p)) continue;
            const Entry e = pack(name, clean(name, load(p), who));
            if (out.size() + Zip::cost(e) > most) throw std::runtime_error("the report is too large");
            out.put(e);
        }
        // a recording's segment with its state and settings, or one save state; the newest first
        for (const char *kind : {"replays", "states"}) {
            std::map<std::string, std::vector<std::string>, std::greater<std::string>> groups;
            if (!fs::is_directory(root / kind)) continue;
            for (const auto &f : fs::directory_iterator(root / kind)) {
                if (!f.is_regular_file()) continue;
                const std::string name = text_of(f.path().filename());
                const size_t stem = name.find(".cycreplay");
                groups[stem == std::string::npos ? name : name.substr(0, stem)].push_back(name);
            }
            for (auto &g : groups) {
                std::sort(g.second.begin(), g.second.end());
                std::vector<Entry> all;
                size_t cost = 0;
                for (const std::string &name : g.second) {
                    const std::string inside = std::string(kind) + "/" + name;
                    all.push_back(pack(inside, clean(name, load(root / kind / path_of(name)), who)));
                    cost += Zip::cost(all.back());
                }
                if (out.size() + cost > most) break;
                for (const Entry &e : all) out.put(e);
            }
        }
        out.close();
        return true;
    } catch (const std::exception &e) {
        std::snprintf(err, err_len, "%s", e.what());
        std::error_code ignored;
        fs::remove(path_of(zip), ignored);
        return false;
    }
}
