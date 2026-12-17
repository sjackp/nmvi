#pragma once
#include "FlowComposer.hpp"

namespace nmvi {
// Each app provides only a native screen. NMVI owns the one shared launcher.
inline Node& required(Node& node,const char* key) {
    if(auto p=node.child(key)) return *p;
    throw std::runtime_error(std::string("missing phone node ")+key);
}
inline Node* byId(Node& node,const std::string& id) {
    if(auto p=node.child("ID"); p && p->text()==id) return &node;
    for(auto& c:node.children) if(auto* hit=byId(c,id)) return hit;
    return nullptr;
}
inline std::set<std::string> composePhone(const fs::path& stream,const std::function<void(const std::string&)>& log) {
    const auto framework=stream.parent_path()/"framework";
    const auto target=stream/"nmvi_phone_flow.zmt";
    std::set<std::string> apps;
    try {
        std::map<std::string,unsigned> counts;
        for(const auto& f:fs::recursive_directory_iterator(stream))
            if(f.is_regular_file() && lower(utf8(f.path().extension()))==".zmt") ++counts[lower(utf8(f.path().stem()))];
        if(fs::exists(stream/"phone")) for(const auto& dir:fs::directory_iterator(stream/"phone")) {
            if(!dir.is_directory()) continue;
            const auto id=utf8(dir.path().filename()), scene="nmvi_app_"+id;
            if(!identifier(id,"",32) || counts[scene]!=1 || !fs::is_regular_file(dir.path()/(scene+".zmt"))) continue;
            const auto data=readFile(dir.path()/(scene+".zmt"));
            RbfReader check(data);
            if(check.root().name!="UIScreen" || check.offset()!=data.size()) throw std::runtime_error("bad screen "+id);
            apps.insert(id);
        }
        if(apps.empty()) {fs::remove(target);return {};}
        const auto bytes=readFile(framework/"phone-base.rbf");
        RbfReader reader(bytes);
        Node flow=reader.root();
        if(required(flow,"ID").text()!="phone_launcher" || reader.offset()!=bytes.size()) throw std::runtime_error("invalid launcher");
        auto& resources=required(required(required(flow,"FlowRoot"),"State"),"Resources");
        auto home=byId(flow,"app_homescreen_view");
        if(!home) throw std::runtime_error("home state missing");
        auto& routes=required(*home,"LinkMap");
        auto& states=required(*home,"Children");
        auto settings=byId(states,"app_settings");
        if(!settings) throw std::runtime_error("settings template missing");
        auto back=required(*settings,"LinkMap").children.at(0);
        setKey(back,"to_settings_main");
        auto dep=std::find_if(resources.children.begin(),resources.children.end(),[](Node& x){
            return x.child("Name") && x.child("Name")->text()=="phone/app_homescreen/screens/homescreen_main";});
        auto route=std::find_if(routes.children.begin(),routes.children.end(),[](Node& x){return keyOf(x)=="to_app_settings";});
        if(dep==resources.children.end() || route==routes.children.end()) throw std::runtime_error("missing launcher templates");
        const Node sceneTemplate=*dep, linkTemplate=*route;
        for(const auto& id:apps) {
            const auto name="nmvi_app_"+id, link="to_"+name;
            if(byId(flow,name) || std::any_of(routes.children.begin(),routes.children.end(),
                [&](const Node& x){return keyOf(x)==link;})) throw std::runtime_error("duplicate phone route");
            auto resource=sceneTemplate, entry=linkTemplate, state=required(*home,"State");
            required(resource,"Name").setText(name);
            required(state,"SceneName").setText(name);
            setKey(entry,link);
            required(required(required(entry,"TargetPath"),"pathElements"),"Item").setText(name);
            resources.children.push_back(resource);
            routes.children.push_back(entry);
            states.children.push_back(Node::element("Item",{Node::leaf("ID",name),state,Node::element("LinkMap",{back})}));
        }
        const auto encoded=encodeRbf(flow,reader.header);
        RbfReader check(encoded);
        if(!(check.root()==flow) || check.offset()!=encoded.size()) throw std::runtime_error("phone flow roundtrip");
        bool wrote=false;
        writeIfChanged(target,framework/"nmvi_phone.tmp",encoded,wrote);
        for(const auto& id:apps) log("[nmvi] composed phone app "+id);
        return apps;
    } catch(const std::exception& e) {
        std::error_code ec;
        fs::remove(target,ec);
        log(std::string("[nmvi] phone composition failed: ")+e.what());
        return {};
    }
}
}
