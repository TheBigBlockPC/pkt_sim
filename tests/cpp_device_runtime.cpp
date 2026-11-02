#include "pkt_project.h"
#include "pkt_sim.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "temporary_directory.h"
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F> static void rejects(F f,const char* message){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,message);}
static std::shared_ptr<const DeviceDescriptor> edited(const DeviceDescriptor& source,const std::string& path,const std::string& data) {
    auto files=source.files;files[path]=data;auto bytes=encode_zip(files);
    return decode_device_descriptor(std::vector<uint8_t>(bytes.begin(),bytes.end()));
}
static bool ping(NetworkProject& project,int a,int b) {
    Simulator sim(project.snapshot());if(!sim.send_icmp(a,b))return false;sim.run_for(1000000);
    for(const auto& event:sim.events())if(event.type.rfind("delivered: ICMP echo reply",0)==0)return true;
    return false;
}
int main(int argc,char** argv)try {
    check(argc==2,"expected catalog path");DeviceCatalog catalog;catalog.load(argv[1]);
    for(const auto& error:catalog.diagnostics)std::cerr<<error<<'\n';
    check(catalog.devices.size()==6 && catalog.diagnostics.empty(),"packaged catalog did not load");
    auto find=[&](const std::string& id){for(const auto& d:catalog.devices)if(d->id==id)return d;throw std::runtime_error("missing device");};
    auto sw=find("cisco-2960-24tt-l"),router=find("cisco-1941"),modem=find("netgear-cm500");
    for(const auto& descriptor:catalog.devices) {
        auto state=descriptor_startup(*descriptor);check(state.at("powered").get<bool>(),"startup did not run");
        NetworkProject p;int dev=p.add_device(descriptor,10,20);
        check(p.device_command(dev,"show version").find(descriptor->model)!=std::string::npos,"Lua CLI did not use device metadata");
        p.device_action(dev,"power-toggle");check(p.snapshot().devices[dev].power=="false","Lua interaction did not power off");
        p.device_action(dev,"reset");check(p.snapshot().devices[dev].power=="true","Lua reset did not power on");
    }
    NetworkProject p;int a=p.add_device(DeviceTemplate::PC,100,100),b=p.add_device(DeviceTemplate::PC,300,100),s=p.add_device(sw,200,200);
    check(p.snapshot().devices[s].ports.size()==27 && rack_device_units(p.snapshot().devices[s])==1,"descriptor hardware/rack units ignored");
    check(!p.port_accepts(s,26,CableKind::Straight) && p.port_accepts(s,26,CableKind::Console),"serial console was treated as Ethernet");
    p.connect(a,0,s,0,CableKind::Straight);p.connect(b,0,s,1,CableKind::Straight);
    check(ping(p,a,b),"descriptor switch did not forward packets");
    auto revision=p.revision();auto undo=p.can_undo();
    p.device_command(s,"show interfaces status");check(p.revision()==revision && p.can_undo()==undo,"inspection changed the project");
    p.device_action(s,"port-toggle","FastEthernet0/1");check(!ping(p,a,b),"disabled port still forwarded");
    check(!p.configured_port(s,0).power.empty(),"administrative state not mirrored");
    p.undo();check(ping(p,a,b),"undo did not restore descriptor port");p.redo();check(!ping(p,a,b),"redo did not disable descriptor port");
    p.device_action(s,"reset");check(ping(p,a,b),"reset did not restore descriptor forwarding");
    p.device_action(s,"power-toggle");check(!ping(p,a,b),"powered-off descriptor still forwarded");
    p.undo();check(ping(p,a,b),"undo did not restore descriptor power");
    revision=p.revision();rejects([&]{p.device_action(s,"undeclared");},"undeclared action accepted");check(p.revision()==revision,"failed script changed history");
    int r=p.add_device(router,400,200);auto port=p.configured_port(r,0);port.ip="10.0.0.1";port.subnet="255.255.255.0";p.update_port(r,0,port);
    p.device_action(r,"port-toggle","GigabitEthernet0/0");check(p.configured_port(r,0).power=="false","Lua did not override IOS interface state");
    p.device_action(r,"reset");check(p.configured_port(r,0).power=="true" && p.configured_port(r,0).ip=="10.0.0.1","reset destroyed addressing or failed to override IOS shutdown");
    NetworkProject routed;int left=routed.add_device(DeviceTemplate::PC,0,0),right=routed.add_device(DeviceTemplate::PC,200,0),gateway=routed.add_device(router,100,100);
    auto address=[&](int dev,int index,const std::string& ip,const std::string& gateway="") {
        auto settings=routed.configured_port(dev,index);settings.ip=ip;settings.subnet="255.255.255.0";settings.gateway=gateway;routed.update_port(dev,index,settings);
    };
    address(left,0,"10.1.0.2","10.1.0.1");address(right,0,"10.2.0.2","10.2.0.1");
    address(gateway,0,"10.1.0.1");address(gateway,1,"10.2.0.1");
    routed.connect(left,0,gateway,0,CableKind::Straight);routed.connect(right,0,gateway,1,CableKind::Straight);
    check(ping(routed,left,right) && ping(routed,right,left),"descriptor router did not forward between configured subnets");
    // Descriptor rack units govern occupancy; desktop modems cannot claim rails.
    NetworkProject rack_project;auto& physical=rack_project.document().snapshots[0].physical;
    PhysicalNode rack;rack.index=1;rack.kind="4";rack.uuid="test:rack";rack.parent=0;rack.name="Rack";rack.uuid_path={"native:lab",rack.uuid};physical.nodes.push_back(rack);physical.nodes[0].children.push_back(1);
    rack_project.add_device(sw,0,70,"root",1);rack_project.add_device(router,0,70,"root",1);
    const auto slots=rack_layout(rack_project.snapshot());check(slots[0]==1 && slots[1]==2,"descriptor rack units did not govern occupancy");
    rejects([&]{rack_project.add_device(modem,0,70,"root",1);},"desktop modem accepted on rack rails");
    // The modem is a transparent educational Ethernet/coax bridge.
    NetworkProject wan;int x=wan.add_device(DeviceTemplate::PC,0,0),y=wan.add_device(DeviceTemplate::PC,200,0);
    int m=wan.add_device(modem,50,50),n=wan.add_device(modem,150,50);
    wan.connect(x,0,m,0,CableKind::Straight);wan.connect(m,1,n,1,CableKind::Coax);wan.connect(n,0,y,0,CableKind::Straight);
    check(ping(wan,x,y),"coax modem bridge did not deliver traffic");
    rejects([&]{wan.connect(x,1,m,1,CableKind::Coax);},"coax cable accepted on a serial port");
    const auto directory=pkt_test::temporary_directory("pkt-device-runtime");
    struct Cleanup {fs::path path;~Cleanup(){std::error_code error;fs::remove_all(path,error);}} cleanup{directory};
    for(const auto& ext:{".netsim",".ptre"}) {
        auto file=directory/std::string("network"+std::string(ext));p.save(file.string());NetworkProject reopened;reopened.open(file.string());
        check(reopened.snapshot().devices[s].descriptor->id==sw->id && reopened.snapshot().devices[s].descriptor_package==sw->package,"native save lost self-contained package");
        check(reopened.device_command(s,"show version").find(sw->model)!=std::string::npos && ping(reopened,a,b),"reopened device lost scripts/forwarding");
    }
    // Sandbox denial, bounded CPU/memory and transactional failure.
    auto base=sw->files.at(sw->startup);
    auto checked=base;auto pos=checked.find("powered = true");checked.replace(pos,14,"powered = (io == nil and os == nil and package == nil and require == nil and debug == nil and load == nil and dofile == nil and getmetatable == nil and pcall == nil)");
    check(descriptor_startup(*edited(*sw,sw->startup,checked)).at("powered").get<bool>(),"sandbox exposed host capabilities");
    auto loop=edited(*sw,sw->startup,"return function() while true do end end");
    revision=p.revision();rejects([&]{p.add_device(loop,0,0);},"infinite Lua loop escaped instruction limit");check(p.revision()==revision,"failed startup mutated project");
    auto memory=edited(*sw,sw->startup,"return function() local text='xxxxxxxx'; while true do text=text..text end end");
    rejects([&]{p.add_device(memory,0,0);},"Lua allocation escaped memory limit");
    auto invalid=edited(*sw,sw->interactions,"return function(state) state.powered='wrong'; return true end");
    int bad=p.add_device(invalid,0,0);revision=p.revision();rejects([&]{p.device_action(bad,"reset");},"invalid returned state accepted");check(p.revision()==revision,"invalid state mutated project");
    auto layout=sw->layout;layout["controls"][1]["action"]="missing";
    rejects([&]{edited(*sw,sw->identity.at("ui").at("layout").get<std::string>(),layout.dump());},"undeclared UI binding accepted");
    rejects([&]{decode_device_descriptor(std::vector<uint8_t>{0,1,2});},"malformed archive accepted");
    std::cout<<"PASS descriptor packages, scripts, sandbox limits, UI bindings, typed ports, switch/coax forwarding, IOS sync, undo/redo and portable native saves\n";
    return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
