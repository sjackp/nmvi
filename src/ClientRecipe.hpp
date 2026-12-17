// Builds a client's screens from stock entries the game supplied.
// recipe.txt lists rows of the game's UI archive and how to arrange them. It holds no game content.
//
//   nmvi-recipe 1
//   source <size> <sha256> <row>
//   tree <path under the stream folder> <sha256>     followed by its parts:
//     = s n                                          subtree n of source s, in file order
//     ^ n                                            new element n built earlier in this screen
//     " hex                                          text run
//     + name kind data attributes children           new element
#pragma once
#include "FlowComposer.hpp"
#include "NmviStartup.hpp"
#include <memory>

namespace nmvi {
struct RecipeSource { uint32_t row = 0, size = 0; uint8_t sha[32]{}; };
struct RecipeOutput { std::string path; uint8_t sha[32]{}; size_t line = 0; };
struct Recipe {
    std::vector<std::string> lines;
    std::vector<RecipeSource> sources;
    std::vector<RecipeOutput> outputs;
};

inline std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out; size_t at = 0;
    for (;;) {
        const auto end = line.find(' ', at);
        out.push_back(line.substr(at, end - at));
        if (end == std::string::npos) return out;
        at = end + 1;
    }
}
inline uint32_t number(const std::string& s) {
    if (s.empty() || s.size() > 9 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
        throw std::runtime_error("bad recipe number");
    return uint32_t(std::stoul(s));
}
inline std::string unhex(const std::string& s) {
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        throw std::runtime_error("bad recipe hex");
    };
    if (s.size() % 2) throw std::runtime_error("bad recipe hex");
    std::string out;
    for (size_t i = 0; i < s.size(); i += 2) out.push_back(char(digit(s[i]) << 4 | digit(s[i + 1])));
    return out;
}
inline void digest(const std::string& s, uint8_t (&out)[32]) {
    const auto bytes = unhex(s);
    if (bytes.size() != 32) throw std::runtime_error("bad recipe hash");
    std::memcpy(out, bytes.data(), 32);
}
// A client may only write its own screens: clients/<own id>/<screen>.zmt or phone/<app>/nmvi_app_<app>.zmt.
inline bool ownedOutput(const std::string& path, const std::string& client) {
    const std::string mine = "clients/" + client + "/", phone = "phone/", ext = ".zmt";
    if (path.size() <= ext.size() || path.compare(path.size() - ext.size(), ext.size(), ext)) return false;
    const auto body = path.substr(0, path.size() - ext.size());
    if (body.compare(0, mine.size(), mine) == 0) return identifier(body.substr(mine.size()), "", 48);
    if (body.compare(0, phone.size(), phone)) return false;
    const auto slash = body.find('/', phone.size());
    if (slash == std::string::npos) return false;
    const auto app = body.substr(phone.size(), slash - phone.size());
    return identifier(app, "", 32) && body.substr(slash + 1) == "nmvi_app_" + app;
}

inline Recipe loadRecipe(const fs::path& file, const std::string& client) {
    Recipe r;
    const auto text = readFile(file);
    if (text.size() > (8u << 20)) throw std::runtime_error("recipe is too large");
    for (size_t at = 0; at < text.size();) {
        auto end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        auto line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        r.lines.push_back(std::move(line));
        at = end + 1;
    }
    if (r.lines.empty() || r.lines[0] != "nmvi-recipe 1") throw std::runtime_error("unsupported recipe");
    std::set<std::string> seen;
    for (size_t i = 1; i < r.lines.size(); ++i) {
        const auto& line = r.lines[i];
        if (line.compare(0, 7, "source ") == 0) {
            const auto f = words(line);
            RecipeSource s;
            if (f.size() != 4) throw std::runtime_error("bad recipe source");
            s.size = number(f[1]); digest(f[2], s.sha); s.row = number(f[3]);
            r.sources.push_back(s);
        } else if (line.compare(0, 5, "tree ") == 0) {
            const auto f = words(line);
            RecipeOutput o;
            if (f.size() != 3 || !ownedOutput(f[1], client) || !seen.insert(f[1]).second)
                throw std::runtime_error("recipe output not allowed");
            o.path = f[1]; digest(f[2], o.sha); o.line = i;
            r.outputs.push_back(o);
        }
    }
    if (r.sources.empty() || r.sources.size() > 64 || r.outputs.empty() || r.outputs.size() > 64)
        throw std::runtime_error("recipe lists no usable entries");
    return r;
}

class RecipeBuilder {
public:
    RecipeBuilder(const Recipe& recipe, const nmvi_startup::ReadEntry& read) : r_(recipe) {
        for (const auto& s : r_.sources) {
            std::string bytes;
            if (!read(s.row, s.size, s.sha, bytes)) throw std::runtime_error("stock entry " + std::to_string(s.row) + " unavailable");
            RbfReader reader(bytes);
            roots_.push_back(std::make_unique<Node>(reader.root()));
            if (reader.offset() != bytes.size()) throw std::runtime_error("trailing data in a stock entry");
            if (header_.empty()) header_ = reader.header;
            if (header_ != reader.header) throw std::runtime_error("mixed stock formats");
            order_.emplace_back();
            walk(*roots_.back(), order_.back());
        }
    }
    std::string build(const RecipeOutput& o) {
        at_ = o.line + 1;
        wanted_.clear(); built_.clear(); count_ = 0;
        for (size_t i = at_; i < r_.lines.size() && r_.lines[i].compare(0, 5, "tree "); ++i)
            if (r_.lines[i].compare(0, 2, "^ ") == 0) wanted_.insert(number(r_.lines[i].substr(2)));
        const auto bytes = encodeRbf(part(0), header_);
        if (at_ < r_.lines.size() && !r_.lines[at_].empty() && r_.lines[at_].compare(0, 5, "tree "))
            throw std::runtime_error("unused recipe lines");
        uint8_t actual[32];
        if (!nmvi_stock::sha256(bytes.data(), bytes.size(), actual) || std::memcmp(actual, o.sha, 32))
            throw std::runtime_error(o.path + " did not build to the tested version");
        return bytes;
    }
private:
    static void walk(const Node& n, std::vector<const Node*>& order) {
        order.push_back(&n);
        for (const auto& a : n.attrs) walk(a, order);
        for (const auto& c : n.children) walk(c, order);
    }
    Node part(int depth) {
        if (depth > 256 || at_ >= r_.lines.size()) throw std::runtime_error("incomplete recipe");
        const auto f = words(r_.lines[at_++]);
        if (f[0] == "=" && f.size() == 3) return *order_.at(number(f[1])).at(number(f[2]));
        if (f[0] == "^" && f.size() == 2) return built_.at(number(f[1]));
        if (f[0] == "\"" && f.size() == 2) { Node t; t.kind = 0xff; t.data = unhex(f[1]); return t; }
        if (f[0] != "+" || f.size() != 6) throw std::runtime_error("bad recipe line " + std::to_string(at_));
        Node n;
        n.name = f[1]; n.kind = uint8_t(number(f[2])); n.data = unhex(f[3]);
        if (n.kind > 6 || n.name.empty()) throw std::runtime_error("bad recipe element");
        const auto id = count_++;
        for (auto k = number(f[4]); k; --k) n.attrs.push_back(part(depth + 1));
        for (auto k = number(f[5]); k; --k) n.children.push_back(part(depth + 1));
        if (wanted_.count(id)) built_.emplace(id, n);
        return n;
    }
    const Recipe& r_;
    std::string header_;
    std::vector<std::unique_ptr<Node>> roots_;
    std::vector<std::vector<const Node*>> order_;
    std::set<uint32_t> wanted_;
    std::map<uint32_t, Node> built_;
    uint32_t count_ = 0;
    size_t at_ = 0;
};
}  // namespace nmvi
