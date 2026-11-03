#include "pkt_device_descriptor.h"
#include "pkt_device_config.h"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <stdexcept>

namespace pkt {
namespace {
using Json=DescriptorJson;
constexpr size_t package_limit=16*1024*1024, state_limit=64*1024;
void require(bool ok,const std::string& message){if(!ok)throw std::runtime_error("Invalid device descriptor: "+message);}
std::string string(const Json& j,const char* key) {
    require(j.contains(key) && j.at(key).is_string(),std::string("missing text: ")+key);
    auto value=j.at(key).get<std::string>();
    require(!value.empty() && value.size()<=4096 && value.find('\0')==value.npos && std::any_of(value.begin(),value.end(),[](unsigned char c){return !std::isspace(c);}),std::string("invalid text: ")+key);return value;
}
double number(const Json& j,const char* key,double min,double max) {
    require(j.contains(key) && j.at(key).is_number(),std::string("missing number: ")+key);
    double value=j.at(key).get<double>();require(std::isfinite(value) && value>=min && value<=max,std::string("out of range: ")+key);return value;
}
Json parse(const std::string& text) {
    require(text.size()<=1024*1024,"JSON exceeds 1 MiB");
    std::vector<std::set<std::string>> keys;
    auto callback=[&](int depth,Json::parse_event_t event,Json& value) {
        require(depth<=32,"JSON nesting limit");
        if(event==Json::parse_event_t::object_start)keys.emplace_back();
        if(event==Json::parse_event_t::key)require(keys.back().insert(value.get<std::string>()).second,"duplicate JSON key");
        if(event==Json::parse_event_t::object_end)keys.pop_back();
        return true;
    };
    return Json::parse(text,callback);
}
std::string path(const ProjectFiles& files,const std::string& name) {
    require(!name.empty() && name.front()!='/' && name.find_first_of("\\:")==name.npos,"unsafe reference");
    size_t begin=0;
    for(size_t i=0;i<=name.size();++i) {
        if(i<name.size())require(static_cast<unsigned char>(name[i])>=32,"control byte in path");
        if(i==name.size() || name[i]=='/') {
            auto part=name.substr(begin,i-begin);require(!part.empty() && part!="." && part!=".." && part.front()!='.',"unsafe reference");begin=i+1;
        }
    }
    require(files.count(name),"missing file: "+name);return name;
}
std::string ref(const ProjectFiles& files,const Json& j,const char* key,const std::string& suffix="") {
    auto value=path(files,string(j,key));
    require(suffix.empty() || (value.size()>=suffix.size() && value.compare(value.size()-suffix.size(),suffix.size(),suffix)==0),"wrong file type: "+value);
    return value;
}

// Lua gets no standard library wholesale. Only these pure operations are visible.
struct Budget {size_t used=0; int instructions=0;};
void* allocate(void* ud,void* ptr,size_t old_size,size_t size) {
    auto& budget=*static_cast<Budget*>(ud);
    if(!ptr)old_size=0;
    if(!size){std::free(ptr);budget.used-=old_size;return nullptr;}
    if(size>8*1024*1024 || budget.used-old_size>8*1024*1024-size)return nullptr;
    void* next=std::realloc(ptr,size);
    if(next)budget.used=budget.used-old_size+size;
    return next;
}
void instruction_hook(lua_State* l,lua_Debug*) {
    void* ud=nullptr;lua_getallocf(l,&ud);auto& budget=*static_cast<Budget*>(ud);
    budget.instructions+=1000;
    if(budget.instructions>200000)luaL_error(l,"device instruction limit exceeded");
}
void push_json(lua_State* l,const Json& value) {
    if(value.is_object()) {
        lua_createtable(l,0,int(value.size()));
        for(auto i=value.begin();i!=value.end();++i){push_json(l,i.value());lua_setfield(l,-2,i.key().c_str());}
    }else if(value.is_array()) {
        lua_createtable(l,int(value.size()),0);
        for(size_t i=0;i<value.size();++i){push_json(l,value[i]);lua_rawseti(l,-2,lua_Integer(i+1));}
    }else if(value.is_string()) {const auto& text=value.get_ref<const std::string&>();lua_pushlstring(l,text.data(),text.size());}
    else if(value.is_boolean())lua_pushboolean(l,value.get<bool>());
    else if(value.is_number())lua_pushnumber(l,value.get<double>());
    else lua_pushnil(l);
}
Json read_json(lua_State* l,int at,int depth,size_t& nodes) {
    require(depth<24 && ++nodes<8192,"script state exceeds structural limits");at=lua_absindex(l,at);
    switch(lua_type(l,at)) {
        case LUA_TBOOLEAN:return bool(lua_toboolean(l,at));
        case LUA_TNUMBER:{double value=lua_tonumber(l,at);require(std::isfinite(value),"script returned nonfinite number");return value;}
        case LUA_TSTRING:{size_t len=0;const char* text=lua_tolstring(l,at,&len);require(len<=state_limit,"script string limit");return std::string(text,len);}
        case LUA_TTABLE:{
            Json object=Json::object();lua_pushnil(l);
            while(lua_next(l,at)) {
                require(lua_type(l,-2)==LUA_TSTRING,"state tables must have string keys");
                size_t len=0;const char* key=lua_tolstring(l,-2,&len);require(len<=256,"state key limit");
                object[std::string(key,len)]=read_json(l,-1,depth+1,nodes);lua_pop(l,1);
            }
            return object;
        }
        default:throw std::runtime_error("Script state must contain only JSON object/scalar values");
    }
}
struct Invocation {
    const DeviceDescriptor& descriptor;
    Json state;
    std::string script,argument,target;
    bool startup=false,cli=false;
};
void pure_library(lua_State* l,const char* name,lua_CFunction open,const char* const* functions) {
    open(l); // leaves original table, not registered as a global
    lua_newtable(l);
    for(size_t i=0;functions[i];++i){lua_getfield(l,-2,functions[i]);lua_setfield(l,-2,functions[i]);}
    lua_setglobal(l,name);lua_pop(l,1);
}
int invoke(lua_State* l) {
    luaL_checkstack(l,128,"descriptor stack limit");
    auto& call=*static_cast<Invocation*>(lua_touserdata(l,1));
    // Base open is not called: no load, dofile, pcall (cannot swallow budget errors),
    // metatables, raw mutation, system APIs, package loader or native extensions.
    lua_pushcfunction(l,[](lua_State* s)->int {luaL_checktype(s,1,LUA_TTABLE);lua_pushinteger(s,luaL_optinteger(s,2,0)+1);lua_rawgeti(s,1,lua_tointeger(s,-1));if(lua_isnil(s,-1))return 0;return 2;});
    lua_setglobal(l,"_ipairs_next");
    // Supply ipairs from the base implementation without opening the base library.
    lua_pushcfunction(l,[](lua_State* s)->int {luaL_checktype(s,1,LUA_TTABLE);lua_getglobal(s,"_ipairs_next");lua_pushvalue(s,1);lua_pushinteger(s,0);return 3;});lua_setglobal(l,"ipairs");
    const char* strings[]={"lower","upper","sub","len",nullptr};
    const char* tables[]={"concat","insert","remove",nullptr};
    pure_library(l,"string",luaopen_string,strings);pure_library(l,"table",luaopen_table,tables);
    // A bounded trim operation replaces unrestricted pattern matching, whose
    // C-level backtracking cannot be stopped by a Lua instruction hook.
    lua_getglobal(l,"string");lua_pushcfunction(l,[](lua_State* s)->int {
        size_t size=0;const char* text=luaL_checklstring(s,1,&size);size_t first=0;size_t last=size;
        auto whitespace=[](unsigned char c){return c==' ' || (c>='\t' && c<='\r');};
        while(first<last && whitespace(text[first]))++first;
        while(last>first && whitespace(text[last-1]))--last;
        lua_pushlstring(s,text+first,last-first);return 1;
    });lua_setfield(l,-2,"trim");lua_pop(l,1);
    // The string library normally installs a metatable exposing all string
    // functions through ("text"):method(). Remove it as well as globals.
    lua_pushliteral(l,"");lua_pushnil(l);lua_setmetatable(l,-2);lua_pop(l,1);
    lua_pushnil(l);lua_setglobal(l,"_VERSION");
    if(luaL_loadbufferx(l,call.descriptor.files.at(call.script).data(),call.descriptor.files.at(call.script).size(),call.script.c_str(),"t")!=LUA_OK)return lua_error(l);
    lua_call(l,0,1);
    if(!lua_isfunction(l,-1))return luaL_error(l,"script must return a callback");
    if(call.startup){push_json(l,call.descriptor.identity);push_json(l,call.descriptor.hardware);lua_call(l,2,1);}
    else {
        push_json(l,call.state);lua_pushvalue(l,-1);lua_setglobal(l,"_instance_state");
        lua_pushlstring(l,call.argument.data(),call.argument.size());
        push_json(l,call.descriptor.identity);push_json(l,call.descriptor.hardware);
        if(call.cli)lua_call(l,4,1);
        else {lua_pushlstring(l,call.target.data(),call.target.size());lua_call(l,5,2);if(!lua_toboolean(l,-2))return luaL_error(l,"%s",lua_type(l,-1)==LUA_TSTRING?lua_tostring(l,-1):"interaction rejected");lua_pop(l,2);lua_getglobal(l,"_instance_state");}
    }
    return 1;
}
Json run(Invocation& call) {
    Budget budget;lua_State* l=lua_newstate(allocate,&budget);
    if(!l)throw std::runtime_error("Cannot allocate device Lua interpreter");
    struct Close {lua_State* l;~Close(){lua_close(l);}} close{l};
    lua_sethook(l,instruction_hook,LUA_MASKCOUNT,1000);
    lua_pushcfunction(l,invoke);lua_pushlightuserdata(l,&call);
    if(lua_pcall(l,1,1,0)!=LUA_OK) {
        const char* error=lua_tostring(l,-1);
        throw std::runtime_error(std::string("Device script: ")+(error?error:"execution failed"));
    }
    size_t nodes=0;Json result=read_json(l,-1,0,nodes);
    require(result.dump().size()<=state_limit,"script result exceeds 64 KiB");return result;
}
}
std::shared_ptr<const DeviceDescriptor> decode_device_descriptor(const std::vector<uint8_t>& bytes) {
    require(bytes.size()<=package_limit,"package exceeds 16 MiB");
    auto result=std::make_shared<DeviceDescriptor>();auto& d=*result;d.package=bytes;
    d.files=decode_zip(std::string(bytes.begin(),bytes.end()),package_limit);
    require(d.files.size()<=128,"too many package entries");
    std::set<std::string> folded;
    for(const auto& file:d.files) {
        path(d.files,file.first);auto name=file.first;
        std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
        require(folded.insert(name).second,"case-insensitive path collision");
        auto suffix=std::filesystem::path(file.first).extension().string();
        require(suffix==".json" || suffix==".svg" || suffix==".png" || suffix==".webp" || suffix==".lua" || suffix==".md" || suffix==".glb" || suffix==".obj" || suffix==".ply" || suffix==".mtl" || suffix==".jpg" || suffix==".jpeg","unsupported member type");
        if(suffix==".json")require(parse(file.second).is_object(),"JSON document must be an object");
        if(suffix==".lua")require(file.second.size()<=1024*1024,"script exceeds 1 MiB");
    }
    auto document=[&](const std::string& name){path(d.files,name);return parse(d.files.at(name));};
    auto manifest=document("manifest.json");
    require(string(manifest,"format")=="ptdev" && manifest.at("format_version").is_number_integer() && manifest.at("format_version")==1,"unsupported format/version");
    require(string(manifest,"device")=="device.json" && string(manifest,"hardware")=="hardware.json","unsupported root documents");
    d.id=string(manifest,"id");d.version=string(manifest,"version");
    require(std::regex_match(d.id,std::regex("[a-z0-9]+(-[a-z0-9]+)*")),"invalid ID");
    require(std::regex_match(d.version,std::regex("[0-9]+\\.[0-9]+\\.[0-9]+")),"invalid package version");
    d.identity=document("device.json");d.hardware=document("hardware.json");
    require(string(d.identity,"id")==d.id,"identity mismatch");
    d.manufacturer=string(d.identity,"manufacturer");d.model=string(d.identity,"model");d.kind=string(d.identity,"kind");d.description=string(d.identity,"description");
    require(d.kind=="switch" || d.kind=="router" || d.kind=="modem","unsupported device kind");
    d.icon=ref(d.files,d.identity.at("assets"),"icon");
    d.startup=ref(d.files,d.identity.at("scripts"),"startup",".lua");d.cli=ref(d.files,d.identity.at("scripts"),"cli",".lua");
    d.interactions=ref(d.files,d.identity.at("ui"),"interactions",".lua");d.layout=document(ref(d.files,d.identity.at("ui"),"layout",".json"));
    const auto& sources=d.identity.at("sources");require(sources.is_array() && !sources.empty(),"missing sources");
    for(const auto& source:sources){string(source,"title");string(source,"sections");require(string(source,"url").rfind("https://",0)==0,"source must use HTTPS");}
    const auto& physical=d.hardware.at("physical");auto mount=string(physical,"mount");
    require(physical.at("rack_units").is_number_integer(),"invalid rack units");d.rack_units=physical.at("rack_units").get<int>();
    require((mount=="rack" && d.rack_units>0 && d.rack_units<=42) || (mount=="desktop" && d.rack_units==0),"invalid mount/rack units");
    if(physical.contains("model")){
        auto member=ref(d.files,physical,"model");
        d.model3d=import_model3d(member,[&](const std::string& name){path(d.files,name);return d.files.at(name);});
    }
    const auto& dims=physical.at("dimensions_mm");d.size={number(dims,"width",.001,10000)/1000,number(dims,"depth",.001,10000)/1000,number(dims,"height",.001,10000)/1000};
    string(physical,"geometry_notes");require(d.hardware.at("specifications").is_object(),"missing specifications");
    const auto& panels=physical.at("panels");require(panels.is_object() && panels.contains("front") && panels.contains("rear"),"missing panels");
    const std::set<std::string> faces={"front","rear","left","right","top","bottom"};
    for(auto i=panels.begin();i!=panels.end();++i){require(faces.count(i.key()),"unknown panel");ref(d.files,panels,i.key().c_str());}
    const auto& ports=d.hardware.at("ports");require(ports.is_array() && !ports.empty() && ports.size()<1000,"invalid ports");
    std::set<std::string> port_ids;
    for(const auto& source:ports) {
        DescriptorPort p;p.id=string(source,"id");require(port_ids.insert(p.id).second,"duplicate port ID");
        p.medium=string(source,"medium");p.connector=string(source,"connector");p.role=string(source,"role");
        require(std::set<std::string>{"lan","wan","uplink","routed","console","auxiliary"}.count(p.role),"unknown port role");
        const auto& pos=source.at("position");p.panel=string(pos,"panel");require(panels.contains(p.panel),"unknown port panel");p.u=number(pos,"u",0,1);p.v=number(pos,"v",0,1);
        const auto& cap=source.at("capabilities");require(cap.is_object(),"invalid capabilities");
        if(p.medium=="ethernet" || p.medium=="fiber") {
            const auto& speeds=cap.at("speeds_mbps");require(speeds.is_array() && !speeds.empty(),"missing port speeds");
            for(const auto& speed:speeds){require(speed.is_number() && speed.get<double>()>0 && speed.get<double>()<=1e9,"invalid port speed");p.speed_mbps=std::max(p.speed_mbps,speed.get<double>());}
            p.kind=(p.medium=="fiber"?"eFiber":"eCopper")+std::string(p.speed_mbps>=1000?"GigabitEthernet":"FastEthernet");
        }else if(p.medium=="coax")p.kind="eCoaxial";
        else if(p.medium=="wifi")p.kind="eAccessPointWirelessG";
        else if(p.medium=="serial")p.kind=p.role=="console"?"eConsole":p.role=="auxiliary"?"eAuxiliary":"eSerial";
        else if(p.medium=="usb")p.kind="eUSB";
        else require(false,"unknown port medium");
        d.ports.push_back(std::move(p));
    }
    const auto& actions=d.layout.at("actions");require(actions.is_array() && !actions.empty(),"missing UI actions");std::set<std::string> action_ids;
    for(const auto& action:actions){require(action.is_string() && !action.get<std::string>().empty(),"invalid action ID");require(action_ids.insert(action.get<std::string>()).second,"duplicate action ID");}
    auto action=[&](const Json& value){require(action_ids.count(string(value,"action")),"undeclared UI action");auto condition=value.value("enabled_when",std::string("always"));require(condition=="always" || condition=="powered","unknown enable condition");};
    std::set<std::string> displayed;
    const auto& views=d.layout.at("views");require(views.is_array() && !views.empty(),"missing views");
    for(const auto& view:views) {
        auto panel=string(view,"panel");require(panels.contains(panel),"unknown UI panel");string(view,"label");ref(d.files,view,"background");
        require(view.at("ports").is_array(),"invalid view ports");
        for(const auto& value:view.at("ports")){require(value.is_string(),"invalid port reference");auto id=value.get<std::string>();require(port_ids.count(id) && displayed.insert(id).second,"missing/duplicate displayed port");auto p=std::find_if(d.ports.begin(),d.ports.end(),[&](const DescriptorPort& p){return p.id==id;});require(p->panel==panel,"wrong UI panel for port");}
        if(view.contains("port_interaction")){action(view.at("port_interaction"));string(view.at("port_interaction"),"description");}
    }
    require(displayed==port_ids,"UI must display every port exactly once");
    const auto& controls=d.layout.at("controls");require(controls.is_array() && controls.size()<=64,"invalid UI controls");std::set<std::string> control_ids;
    for(const auto& control:controls) {
        require(control_ids.insert(string(control,"id")).second,"duplicate control ID");string(control,"label");string(control,"description");auto type=string(control,"type");
        if(type=="button")action(control);
        else if(type=="terminal"){require(string(control,"handler")=="cli","unknown terminal handler");string(control,"placeholder");}
        else if(type=="indicator"){Json::json_pointer binding(string(control,"bind"));(void)binding;string(control,"on_text");string(control,"off_text");}
        else require(false,"unknown UI control type");
    }
    return result;
}
void DeviceCatalog::load(const std::string& directory) {
    devices.clear();diagnostics.clear();std::error_code ec;
    if(!std::filesystem::is_directory(directory,ec)){diagnostics.push_back("Device catalog directory not found: "+directory);return;}
    std::vector<std::filesystem::path> paths;
    for(const auto& entry:std::filesystem::directory_iterator(directory))if(entry.path().extension()==".ptdev")paths.push_back(entry.path());
    std::sort(paths.begin(),paths.end());std::set<std::string> ids;
    for(const auto& path:paths)try {
        std::ifstream file(path,std::ios::binary|std::ios::ate);require(bool(file) && file.tellg()>=0 && uint64_t(file.tellg())<=package_limit,"cannot read bounded package");
        std::vector<uint8_t> bytes(size_t(file.tellg()));file.seekg(0);require(bool(file.read(reinterpret_cast<char*>(bytes.data()),bytes.size())),"cannot read package");
        auto descriptor=decode_device_descriptor(bytes);require(ids.insert(descriptor->id).second,"duplicate catalog identity");devices.push_back(std::move(descriptor));
    }catch(const std::exception& error){diagnostics.push_back(path.filename().string()+": "+error.what());}
}
void validate_descriptor_state(const DeviceDescriptor& descriptor,const Json& state) {
    size_t nodes=0;
    auto visit=[&](auto&& visit,const Json& value,int depth)->void {
        require(depth<24 && ++nodes<8192,"instance state exceeds structural limits");
        require(value.is_object() || value.is_string() || value.is_boolean() || value.is_number(),"state values must be objects or scalars");
        if(value.is_object())for(auto i=value.begin();i!=value.end();++i){require(i.key().size()<=256,"state key limit");visit(visit,i.value(),depth+1);}
        if(value.is_number())require(std::isfinite(value.get<double>()),"nonfinite state value");
    };
    visit(visit,state,0);
    require(state.is_object() && state.contains("powered") && state.at("powered").is_boolean(),"state.powered must be boolean");
    string(state,"hostname");require(state.at("ports").is_object() && state.at("ports").size()==descriptor.ports.size(),"state port inventory mismatch");
    for(const auto& port:descriptor.ports)require(state.at("ports").contains(port.id) && state.at("ports").at(port.id).is_object() && state.at("ports").at(port.id).at("admin_up").is_boolean(),"invalid port administrative state");
    require(state.dump().size()<=state_limit,"state exceeds 64 KiB");
}
void restore_device_descriptor(Device& device) {
    require(device.descriptor_state.size()<=state_limit,"state exceeds 64 KiB");
    if(!device.descriptor || device.descriptor->package!=device.descriptor_package)device.descriptor=decode_device_descriptor(device.descriptor_package);
    validate_descriptor_state(*device.descriptor,parse(device.descriptor_state));
    const auto& d=*device.descriptor;
    require(device.model==d.model && device.kind==(d.kind=="switch"?"Switch":d.kind=="router"?"Router":"Modem"),"device identity mismatch");
    require(device.ports.size()==d.ports.size(),"hardware inventory mismatch");
    for(size_t i=0;i<device.ports.size();++i)require(device.ports[i].name==d.ports[i].id && device.ports[i].kind==d.ports[i].kind,"port identity mismatch");
}
Json descriptor_startup(const DeviceDescriptor& descriptor) {
    Invocation call{descriptor,Json::object(),descriptor.startup,"","",true,false};auto state=run(call);validate_descriptor_state(descriptor,state);return state;
}
Json descriptor_state(const Device& device) {
    require(bool(device.descriptor),"device has no descriptor");
    Json state=device.descriptor_state.empty()?Json::object():parse(device.descriptor_state);
    state["powered"]=device.power!="false" && device.power!="0";state["hostname"]=device.system_name.empty()?device.name:device.system_name;
    auto config=device_configuration(device);state["ports"]=Json::object();
    for(size_t i=0;i<device.ports.size();++i)state["ports"][device.ports[i].name]={{"admin_up",config.interfaces[i].enabled}};
    validate_descriptor_state(*device.descriptor,state);return state;
}
Json descriptor_interact(const Device& device,const std::string& action,const std::string& target) {
    require(bool(device.descriptor),"missing descriptor");const auto& d=*device.descriptor;
    require(std::find(d.layout.at("actions").begin(),d.layout.at("actions").end(),action)!=d.layout.at("actions").end(),"undeclared action");
    Invocation call{d,descriptor_state(device),d.interactions,action,target,false,false};auto state=run(call);validate_descriptor_state(d,state);return state;
}
std::string descriptor_cli(const Device& device,const std::string& command) {
    require(command.size()<=4096,"terminal input exceeds 4096 bytes");require(bool(device.descriptor),"missing descriptor");const auto& d=*device.descriptor;
    Invocation call{d,descriptor_state(device),d.cli,command,"",false,true};auto result=run(call);require(result.is_string(),"CLI callback must return text");return result.get<std::string>();
}
}
