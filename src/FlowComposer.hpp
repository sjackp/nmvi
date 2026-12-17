// NMVI startup flow composer.
//
// Runs inside the VISE provider immediately before its single stream scan, so the
// engine only ever sees one finished shops_main flow. It reads the stock flow base,
// adds one resource, link and child state per accepted client manifest (the same
// edits MakeNativeShop.py made at build time) and writes stream/nui_vi_flow.zmt.
// Clients are composed in id order, so installation and discovery order do not matter.
// Any declaration shared by two clients, or by a client and the stock flow, rejects
// every client involved. Nothing here throws to the caller.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace nmvi {

namespace fs = std::filesystem;

// ---- RBF0 (lossless) ----------------------

struct Node {
    std::string name;
    uint8_t kind = 0;       // 0 element, 1..6 typed leaf, 0xff raw text chunk
    std::string data;       // element: 4 header bytes; leaf: payload; raw: bytes
    std::vector<Node> attrs;
    std::vector<Node> children;

    bool raw() const { return kind == 0xff; }
    Node* child(const std::string& n) {
        for (auto& c : children) if (!c.raw() && c.name == n) return &c;
        return nullptr;
    }
    std::string text() const {
        std::string s;
        for (const auto& c : children) if (c.raw()) s += c.data;
        while (!s.empty() && s.back() == '\0') s.pop_back();
        return s;
    }
    void setText(const std::string& v) { children = {rawText(v)}; }
    static Node rawText(const std::string& v) {
        Node n; n.kind = 0xff; n.data = v; n.data.push_back('\0'); return n;
    }
    static Node element(const std::string& n, std::vector<Node> kids = {}) {
        Node e; e.name = n; e.data.assign(4, '\0'); e.children = std::move(kids); return e;
    }
    static Node leaf(const std::string& n, const std::string& v) {
        Node e = element(n); e.setText(v); return e;
    }
    bool operator==(const Node& o) const {
        return name == o.name && kind == o.kind && data == o.data && attrs == o.attrs && children == o.children;
    }
};

class RbfReader {
public:
    explicit RbfReader(const std::string& d) : d_(d) {
        if (d_.compare(0, 4, "RBF0") != 0) throw std::runtime_error("not RBF0");
        off_ = 4;
        if (d_.size() >= 6 && uint8_t(d_[4]) == 0xfb && uint8_t(d_[5]) == 0xff) {
            off_ = 6;
            numberSize_ = integer(2) >= 1 ? 8 : 4;
        }
        header = d_.substr(0, off_);
    }
    Node root() { return element(unsigned(integer(2))); }
    size_t offset() const { return off_; }
    std::string header;

private:
    std::string take(size_t n) {
        if (off_ + n > d_.size()) throw std::runtime_error("truncated RBF0");
        std::string r = d_.substr(off_, n);
        off_ += n;
        return r;
    }
    uint64_t integer(size_t n) {
        const std::string b = take(n);
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) v |= uint64_t(uint8_t(b[i])) << (8 * i);
        return v;
    }
    Node element(unsigned token, int depth = 0) {
        if (depth > 256) throw std::runtime_error("RBF0 nesting too deep");
        const unsigned kind = token >> 12, index = token & 4095;
        if (index == names_.size()) names_.push_back(take(size_t(integer(2))));
        if (index >= names_.size()) throw std::runtime_error("bad RBF0 name index");
        Node n;
        n.name = names_[index];
        n.kind = uint8_t(kind);
        if (kind) {
            switch (kind) {
            case 1: case 4: n.data = take(numberSize_); break;
            case 2: case 3: break;
            case 5: n.data = take(12); break;
            case 6: { std::string c = take(2); n.data = c + take(uint8_t(c[0]) | uint8_t(c[1]) << 8); break; }
            default: throw std::runtime_error("unknown RBF0 kind");
            }
            return n;
        }
        n.data = take(4);
        const uint64_t count = integer(2);
        for (uint64_t i = 0; i < count; ++i) n.attrs.push_back(element(unsigned(integer(2)), depth + 1));
        for (;;) {
            const unsigned t = unsigned(integer(2));
            if (t == 0xffff) break;
            if (t == 0xfffd) { Node r; r.kind = 0xff; r.data = take(size_t(integer(4))); n.children.push_back(std::move(r)); }
            else n.children.push_back(element(t, depth + 1));
        }
        return n;
    }
    const std::string& d_;
    size_t off_ = 0;
    size_t numberSize_ = 4;
    std::vector<std::string> names_;
};

inline std::string encodeRbf(const Node& root, const std::string& header) {
    std::map<std::string, unsigned> names;
    std::string out = header;
    auto u16 = [&](unsigned v) { out.push_back(char(v & 0xff)); out.push_back(char(v >> 8 & 0xff)); };
    std::function<void(const Node&)> write = [&](const Node& e) {
        if (e.raw()) {
            u16(0xfffd);
            const uint32_t n = uint32_t(e.data.size());
            for (int i = 0; i < 4; ++i) out.push_back(char(n >> (8 * i) & 0xff));
            out += e.data;
            return;
        }
        const auto found = names.find(e.name);
        const bool fresh = found == names.end();
        const unsigned index = fresh ? unsigned(names.size()) : found->second;
        if (fresh) names.emplace(e.name, index);
        if (index > 4095) throw std::runtime_error("too many RBF0 names");
        u16(unsigned(e.kind) << 12 | index);
        if (fresh) { u16(unsigned(e.name.size())); out += e.name; }
        out += e.data;
        if (!e.kind) {
            u16(unsigned(e.attrs.size()));
            for (const auto& a : e.attrs) write(a);
            for (const auto& c : e.children) write(c);
            u16(0xffff);
        }
    };
    write(root);
    return out;
}

inline std::string keyOf(const Node& n) {
    for (const auto& a : n.attrs)
        if (a.name == "key" && a.data.size() >= 2) return a.data.substr(2);
    return {};
}

inline void setKey(Node& n, const std::string& v) {
    for (auto& a : n.attrs) if (a.name == "key") {
        a.data.clear();
        a.data.push_back(char(v.size() & 0xff));
        a.data.push_back(char(v.size() >> 8 & 0xff));
        a.data += v;
        return;
    }
    throw std::runtime_error("link has no key");
}

// ---- Identities -----------------------------------------------------------------------------

inline uint32_t joaat(const std::string& s) {  // PageRegistry.joaat: no case folding
    uint32_t h = 0;
    for (unsigned char c : s) { h += c; h += h << 10; h ^= h >> 6; }
    h += h << 3; h ^= h >> 11; return h + (h << 15);
}

inline std::string utf8(const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }
inline std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
inline std::string upper(std::string s) { for (auto& c : s) if (c >= 'a' && c <= 'z') c -= 32; return s; }
inline std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

inline bool identifier(const std::string& s, const char* prefix, size_t maxLen, bool upperCase = false) {
    const size_t p = std::strlen(prefix);
    if (s.size() <= p || s.size() > maxLen || s.compare(0, p, prefix) != 0) return false;
    const char first = s[0];
    if (!(upperCase ? (first >= 'A' && first <= 'Z') : (first >= 'a' && first <= 'z'))) return false;
    return std::all_of(s.begin(), s.end(), [&](char c) {
        return c == '_' || (c >= '0' && c <= '9') ||
               (upperCase ? (c >= 'A' && c <= 'Z') : (c >= 'a' && c <= 'z'));
    });
}

inline bool label(const std::string& s) {
    return !s.empty() && s.size() <= 48 &&
           std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c < 0x7f && c != '|'; });
}

// ---- Manifests -------------------------------------------------------------------------------

struct Client {
    std::string id, title, resource, route, channels;
    unsigned hotkey = 0, rows = 0;
    std::vector<std::string> screens; // client-driven group, entry first
    std::vector<std::string> channelNames() const {
        std::vector<std::string> out;
        for (const char* kind : {"FOCUS", "PICK"})
            for (unsigned i = 1; i <= rows; ++i) out.push_back(channels + "_" + kind + "_" + std::to_string(i));
        out.push_back(channels + "_BACK");
        return out;
    }
};

// Reserved by the capture mod and earlier stock diagnostics, as in PageRegistry.py.
constexpr unsigned kReservedKeys[] = {6, 8, 11, 12};

inline bool parseManifest(const fs::path& file, const std::string& folder, Client& c, std::string& why) {
    std::ifstream in(file, std::ios::binary);
    if (!in) { why = "unreadable client.ini"; return false; }
    std::map<std::string, std::string> kv;
    std::string line, section;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[') { section = lower(line); continue; }
        const auto eq = line.find('=');
        if (section != "[client]" || eq == std::string::npos) continue;
        const std::string key = lower(trim(line.substr(0, eq)));
        if (kv.count(key)) { why = "repeated key " + key; return false; }
        kv[key] = trim(line.substr(eq + 1));
    }
    // A contextual shop drives private events itself. Every screen must be present.
    if (kv.count("screens")) {
        c.id=kv["id"]; c.title=kv["title"]; c.route=kv["route"]; c.channels=kv["channels"];
        if (!identifier(c.id,"",32) || c.id!=folder || !label(c.title) ||
            !identifier(c.route,"to_",48) || !identifier(c.channels,"",40,true) ||
            kv.count("hotkey") || kv.count("rows") || kv.count("resource")) {
            why="invalid contextual client"; return false;
        }
        std::string names=kv["screens"];
        for (;;) {
            auto split=names.find('|');
            auto name=trim(names.substr(0,split));
            if (!identifier(name,(c.id+"_").c_str(),48) || c.screens.size()>=32 ||
                std::find(c.screens.begin(),c.screens.end(),name)!=c.screens.end()) {
                why="invalid or duplicate group screen"; return false;
            }
            c.screens.push_back(name);
            if (split==std::string::npos) break;
            names.erase(0,split+1);
        }
        c.resource=c.screens.front();
        return true;
    }
    for (const char* k : {"id", "title", "resource", "route", "channels", "hotkey", "rows"})
        if (!kv.count(k)) { why = std::string("missing ") + k; return false; }
    c.id = kv["id"]; c.title = kv["title"]; c.resource = kv["resource"];
    c.route = kv["route"]; c.channels = kv["channels"];
    if (!identifier(c.id, "", 32) || c.id != folder) { why = "id must be lowercase and equal the folder name"; return false; }
    if (!label(c.title)) { why = "invalid title"; return false; }
    if (!identifier(c.resource, "nui_vi_", 48)) { why = "resource must be nui_vi_[a-z0-9_]+"; return false; }
    if (!identifier(c.route, "to_nui_vi_", 48)) { why = "route must be to_nui_vi_[a-z0-9_]+"; return false; }
    if (!identifier(c.channels, "", 40, true)) { why = "channels must be [A-Z][A-Z0-9_]*"; return false; }
    const std::string key = upper(kv["hotkey"]);
    unsigned f = 0;
    if (key.size() >= 2 && key.size() <= 3 && key[0] == 'F' &&
        std::all_of(key.begin() + 1, key.end(), [](char ch) { return ch >= '0' && ch <= '9'; }))
        f = unsigned(std::stoul(key.substr(1)));
    if (f < 1 || f > 12 || std::count(std::begin(kReservedKeys), std::end(kReservedKeys), f)) {
        why = "hotkey must be F1-F12 excluding F6, F8, F11 and F12"; return false;
    }
    c.hotkey = f;
    std::string rows = kv["rows"];
    size_t start = 0;
    for (;;) {
        const auto bar = rows.find('|', start);
        const std::string item = trim(rows.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (!label(item)) { why = "invalid row label"; return false; }
        ++c.rows;
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    if (c.rows < 1 || c.rows > 8) { why = "rows must list 1 to 8 labels"; return false; }
    return true;
}

// ---- Composition -----------------------------------------------------------------------------

struct FlowEdit {
    Node root;
    std::string header;
    Node* resources = nullptr;
    Node* baseScene = nullptr;
    Node* links = nullptr;
    Node* children = nullptr;
    Node* mainState = nullptr;
    Node* listLink = nullptr;
    std::vector<std::string> reserved;
};

inline Node* firstElement(Node* n) {
    if (!n) return nullptr;
    for (auto& c : n->children) if (!c.raw()) return &c;
    return nullptr;
}

inline bool openBase(const std::string& bytes, FlowEdit& f, std::string& why) {
    RbfReader r(bytes);
    f.root = r.root();
    f.header = r.header;
    if (r.offset() != bytes.size() || encodeRbf(f.root, f.header) != bytes) { why = "base flow is not lossless RBF0"; return false; }
    Node* loader = f.root.child("FlowRoot");
    Node* state = loader ? loader->child("State") : nullptr;
    f.resources = state ? state->child("Resources") : nullptr;
    Node* top = loader ? firstElement(loader->child("Children")) : nullptr;
    Node* main = top ? firstElement(top->child("Children")) : nullptr;
    if (!f.resources || !main || !main->child("ID") || main->child("ID")->text() != "shops_main") {
        why = "base flow lacks shops_main"; return false;
    }
    f.links = main->child("LinkMap");
    f.children = main->child("Children");
    f.mainState = main->child("State");
    if (!f.links || !f.children || !f.mainState) { why = "shops_main lacks LinkMap, Children or State"; return false; }
    for (auto& n : f.resources->children) {
        if (n.raw() || !n.child("Name")) continue;
        f.reserved.push_back(n.child("Name")->text());
        if (!f.baseScene && n.child("Name")->text() == "shops/screens/shops_main") f.baseScene = &n;
    }
    for (auto& n : f.links->children) {
        if (n.raw()) continue;
        f.reserved.push_back(keyOf(n));
        if (!f.listLink && keyOf(n) == "to_list_view") f.listLink = &n;
    }
    for (auto& n : f.children->children)
        if (!n.raw() && n.child("ID")) f.reserved.push_back(n.child("ID")->text());
    if (!f.baseScene || !f.listLink || !f.listLink->child("TargetPath") ||
        !f.listLink->child("TargetPath")->child("pathElements")) {
        why = "base flow lacks the stock scene or to_list_view"; return false;
    }
    for (const char* s : {"nui_vi_flow", "shops_main", "shops/screens/shops_main", "shops/shops_main",
                          "to_nativeuivi_stock_harness_missing"})
        f.reserved.push_back(s);
    return true;
}

// Same edits, in the same order, as MakeNativeShop.py --pages.
inline void addClient(FlowEdit& f, const Client& c) {
    const Node routeTemplate = *f.listLink;
    Node link = routeTemplate;
    setKey(link, c.route);
    link.child("TargetPath")->child("pathElements")->children = {Node::leaf("Item", c.resource)};
    f.links->children.push_back(std::move(link));
    const auto screens = c.screens.empty() ? std::vector<std::string>{c.resource} : c.screens;
    // Copy templates before appending to their vectors.
    const Node sceneTemplate = *f.baseScene;
    for (const auto& name : screens) {
        Node resource = sceneTemplate;
        resource.child("Name")->setText(name);
        Node state = *f.mainState;
        Node hide; hide.name = "HideSceneOnAttachment"; hide.kind = 2;
        state.children = {Node::leaf("ParentPath","MV_ShopMenu"),hide,Node::leaf("SceneName",name)};
        Node links = Node::element("LinkMap");
        for (const auto& other : screens) if (other!=name) {
            Node sibling = routeTemplate;
            setKey(sibling,"to_"+other);
            sibling.child("TargetPath")->child("pathElements")->children =
                {Node::leaf("Item","^"),Node::leaf("Item",other)};
            links.children.push_back(std::move(sibling));
        }
        f.resources->children.push_back(std::move(resource));
        f.children->children.push_back(Node::element("Item",{Node::leaf("ID",name),state,links}));
    }
    f.baseScene = nullptr;  // invalidated by the append above
    for (auto& n : f.resources->children)
        if (!n.raw() && n.child("Name") && n.child("Name")->text() == "shops/screens/shops_main") { f.baseScene = &n; break; }
    f.listLink = nullptr;
    for (auto& n : f.links->children)
        if (!n.raw() && keyOf(n) == "to_list_view") { f.listLink = &n; break; }
}

struct Result {
    std::vector<Client> accepted;
    bool wroteFlow = false, removedFlow = false;
};

inline std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + utf8(p));
    return std::string(std::istreambuf_iterator<char>(in), {});
}

inline void writeIfChanged(const fs::path& target, const fs::path& temp, const std::string& bytes, bool& wrote) {
    std::error_code ec;
    if (fs::exists(target, ec)) {
        try { if (readFile(target) == bytes) return; } catch (...) {}
    }
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        if (!out) throw std::runtime_error("cannot write " + utf8(temp));
    }
    fs::remove(target, ec);
    fs::rename(temp, target);
    wrote = true;
}

// streamDir: the provider's stream_dir (.../NativeUIVI-probe/stream).
// The framework base lives beside it, outside the scanned tree: ../framework/flow-base.rbf.
inline Result compose(const fs::path& streamDir, const std::function<void(const std::string&)>& log) {
    Result result;
    const fs::path base = streamDir.parent_path() / "framework" / "flow-base.rbf";
    const fs::path output = streamDir / "nui_vi_flow.zmt";
    const fs::path clientsDir = streamDir / "clients";
    std::error_code ec;
    auto removeFlow = [&](const char* why) {
        std::error_code rc;
        if (fs::exists(output, rc)) {
            fs::remove(output, rc);
            result.removedFlow = !rc;
            log(std::string("[nmvi] ") + why + (rc ? "; could not remove old flow: " + rc.message()
                                                    : "; removed composed flow, stock flow stays in use"));
        } else {
            log(std::string("[nmvi] ") + why + "; stock flow stays in use");
        }
    };
    try {
        if (!fs::exists(base, ec)) { log("[nmvi] framework flow base not installed; composer idle"); return result; }
        FlowEdit flow;
        std::string why;
        if (!openBase(readFile(base), flow, why)) { removeFlow(("base flow rejected: " + why).c_str()); return result; }

        // Every <resource>.zmt under the stream tree, to reject stray or duplicate copies.
        std::map<std::string, std::vector<fs::path>> zmts;
        for (fs::recursive_directory_iterator it(streamDir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            if (lower(utf8(it->path().extension())) == ".zmt")
                zmts[lower(utf8(it->path().stem()))].push_back(it->path());
        }

        std::vector<Client> candidates;
        if (fs::is_directory(clientsDir, ec)) {
            std::vector<fs::path> folders;
            for (fs::directory_iterator it(clientsDir, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_directory(ec)) folders.push_back(it->path());
            std::sort(folders.begin(), folders.end());
            for (const auto& folder : folders) {
                const std::string name = utf8(folder.filename());
                const fs::path ini = folder / "client.ini";
                if (!fs::exists(ini, ec)) { log("[nmvi] client folder " + name + " has no client.ini; skipped"); continue; }
                Client c;
                if (!parseManifest(ini, name, c, why)) { log("[nmvi] client " + name + " rejected: " + why); continue; }
                bool complete = true;
                auto screens = c.screens;
                if (screens.empty()) screens.push_back(c.resource);
                for (const auto& name : screens) {
                    const auto& copies = zmts[name];
                    if (copies.size()!=1 || copies.front().parent_path()!=folder) {
                        log("[nmvi] client "+c.id+" rejected: expected exactly one "+name+".zmt in its own folder");
                        complete = false;
                    }
                }
                if (!complete) continue;
                candidates.push_back(c);
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const Client& a, const Client& b) { return a.id < b.id; });

        // Identity conflicts, evaluated over the whole set so the outcome is order-independent.
        std::map<uint32_t, std::string> stock;
        for (const auto& s : flow.reserved) if (!s.empty()) stock.emplace(joaat(lower(s)), s);
        std::map<uint32_t, std::set<size_t>> owners;
        std::map<uint32_t, std::string> names;
        std::map<unsigned, std::set<size_t>> keys;
        std::vector<std::string> reasons(candidates.size());
        for (size_t i = 0; i < candidates.size(); ++i) {
            const Client& c = candidates[i];
            std::vector<std::string> ids{c.resource, c.route};
            for (const auto& screen : c.screens) {
                ids.push_back(screen);
                ids.push_back("to_"+screen);
            }
            if (!c.screens.empty()) ids.push_back(c.channels);
            for (const auto& ch : c.channelNames()) ids.push_back(ch);
            for (const auto& n : ids) for (uint32_t h : {joaat(n), joaat(lower(n))}) {
                owners[h].insert(i);
                names.emplace(h, n);
                if (stock.count(h) && reasons[i].empty()) reasons[i] = n + " collides with stock " + stock[h];
            }
            if (c.hotkey) keys[c.hotkey].insert(i);
        }
        for (const auto& [h, who] : owners) if (who.size() > 1) for (size_t i : who) if (reasons[i].empty()) {
            std::string others;
            for (size_t j : who) if (j != i) others += (others.empty() ? "" : ", ") + candidates[j].id;
            reasons[i] = "declares " + names[h] + " also declared by " + others;
        }
        for (const auto& [k, who] : keys) if (who.size() > 1) for (size_t i : who) if (reasons[i].empty()) {
            std::string others;
            for (size_t j : who) if (j != i) others += (others.empty() ? "" : ", ") + candidates[j].id;
            reasons[i] = "hotkey F" + std::to_string(k) + " also declared by " + others;
        }
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (!reasons[i].empty()) { log("[nmvi] client " + candidates[i].id + " rejected: " + reasons[i]); continue; }
            addClient(flow, candidates[i]);
            result.accepted.push_back(candidates[i]);
        }
        if (result.accepted.empty()) { removeFlow("no accepted clients"); return result; }

        const std::string bytes = encodeRbf(flow.root, flow.header);
        RbfReader check(bytes);
        if (!(check.root() == flow.root) || check.offset() != bytes.size()) throw std::runtime_error("composed flow failed re-read");
        writeIfChanged(output, base.parent_path() / "nui_vi_flow.tmp", bytes, result.wroteFlow);
        for (const auto& c : result.accepted)
            log("[nmvi] composed client " + c.id + ": resource=" + c.resource + " route=" + c.route +
                " channels=" + c.channels + (c.hotkey ? " rows=" + std::to_string(c.rows) +
                " key=Ctrl+Shift+F" + std::to_string(c.hotkey) : " contextual screens=" + std::to_string(c.screens.size())));
        log("[nmvi] flow " + std::string(result.wroteFlow ? "written" : "unchanged") + ": " +
            std::to_string(result.accepted.size()) + " client(s), " + std::to_string(bytes.size()) + " bytes");
    } catch (const std::exception& e) {
        result.accepted.clear();
        removeFlow((std::string("composition failed: ") + e.what()).c_str());
    } catch (...) {
        result.accepted.clear();
        removeFlow("composition failed");
    }
    return result;
}

}  // namespace nmvi
