// Included in NMVI.cpp, on the game script thread only.
namespace phone {
struct App {
    const NMVI_Phone* client=nullptr;
    uint64_t picture=0;
    uint32_t tile=0;
    ULONGLONG retry=0, until=0;
    bool warned=false, attempted=false;
};
std::map<std::string,App> apps;
vise_gameui_api_v1 ui{};
using HasPhone=int(*)(const char*);

void discover(const std::vector<HMODULE>& list) {
    HasPhone present=nullptr;
    std::map<std::string,const NMVI_Phone*> offers;
    for(auto module:list) {
        if(!present) present=symbol<HasPhone>(module,"NMVI_HasPhone");
        auto get=symbol<NMVI_GetPhoneFn>(module,"NMVI_GetPhone");
        auto c=get?get():nullptr;
        if(!c || c->size<sizeof(*c) || c->abi!=NMVI_ABI_VERSION || !c->id ||
           !c->title || !c->select || !c->channelPrefix || !c->rows || c->rows>64) continue;
        if(!offers.emplace(c->id,c).second) offers[c->id]=nullptr;
    }
    for(auto& pair:apps) pair.second.client=nullptr;
    if(!present) return;
    for(auto& [id,c]:offers) if(c && present(id.c_str())) apps[id].client=c;
}
bool ready() {
    if(ui.ctx) return true;
    using Get=int(VISE_CALL*)(void*,uint32_t);
    auto core=GetModuleHandleW(L"vise_core.dll");
    auto get=core?symbol<Get>(core,"vise_core_get_gameui_api"):nullptr;
    vise_gameui_api_v1 api{};
    if(!get || !get(&api,sizeof(api)) || api.size<offsetof(vise_gameui_api_v1,phone_app_poll)+sizeof(api.phone_app_poll) ||
       api.version!=VISE_GAMEUI_API_VERSION || !api.ctx || !api.phone_app_add || !api.phone_app_poll ||
       !api.picture_load || !api.phone_is_open) return false;
    ui=api;
    return true;
}
void tick(ULONGLONG now) {
    if(apps.empty() || !ready()) return;
    for(auto& [id,a]:apps) {
        auto c=a.client;
        if(!c) continue;
        if(!a.tile) {
            if(now<a.retry || !CAM::IS_SCREEN_FADED_IN()) continue;
            a.retry=now+3000;
            const std::string name="nmvi_app_"+id;
            if(!a.picture) {
                const auto status=ui.picture_load(ui.ctx,(name+".png").c_str(),name.c_str(),&a.picture);
                if(!a.picture) {
                    if(!a.warned) log("Phone %s picture unavailable status=%d.",id.c_str(),int(status));
                    a.warned=true;
                    continue;
                }
            }
            const auto status=ui.phone_app_add(ui.ctx,name.c_str(),c->title,a.picture,&a.tile);
            log("Phone %s tile=%08x status=%d (nonzero id may be queued).",id.c_str(),a.tile,int(status));
            if(!a.tile) continue;
        }
        uint32_t launched=0;
        if(ui.phone_app_poll(ui.ctx,a.tile,&launched)==0 && launched==a.tile) {
            log("Phone %s launch received.",id.c_str());
            if(c->publish) c->publish();
            a.until=now+1200;
            a.attempted=false;
        }
        if(a.until) {
            int32_t open=0;
            if(now>=a.until || ui.phone_is_open(ui.ctx,&open)!=0 || !open) {
                log("Phone %s route expired or home closed.",id.c_str());
                a.until=0;
                continue;
            }
            const Hash route=hashName(("to_nmvi_app_"+id).c_str());
            for(Hash hostId:{hashName("cellphone"),hashName("phone_launcher"),hashName("phone")}) {
                const bool active=engine<bool(*)(Hash)>(activeRva)(hostId);
                if(!a.attempted) log("Phone %s host=%08x active=%d route=%08x.",id.c_str(),hostId,int(active),route);
                if(active && engine<bool(*)(Hash,Hash)>(linkRva)(hostId,route)) {
                    log("Phone %s route accepted host=%08x.",id.c_str(),hostId);
                    a.until=0;
                    break;
                }
            }
            a.attempted=true;
        }
        uintptr_t queue=0;
        if(!read(image+eventQueueRva,queue) || !queue) continue;
        for(unsigned i=1;i<=c->rows;++i) {
            if(privateEvent(std::string(c->channelPrefix)+std::to_string(i))) {
                log("Phone %s selected row %u.",id.c_str(),i);
                c->select(i);
                break;
            }
        }
    }
}
}
