#include "pkt_project.h"
#include "pkt_sim.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "temporary_directory.h"
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class F>static void rejects(F f,const char* message){try{f();}catch(const std::exception&){return;}throw std::runtime_error(message);}
static bool ping(Simulator& sim,int a,int b){size_t start=sim.events().size();if(!sim.send_icmp(a,b))return false;sim.run_for(1000000);for(size_t i=start;i<sim.events().size();++i)if(sim.events()[i].type.rfind("delivered: ICMP echo reply",0)==0)return true;return false;}
static NetworkProject lan(){NetworkProject p;int a=p.add_device(DeviceTemplate::PC,200,150),b=p.add_device(DeviceTemplate::PC,600,150),s=p.add_device(DeviceTemplate::Switch,400,300);p.connect(a,0,s,0,CableKind::Straight);p.connect(b,0,s,1,CableKind::CrossOver);return p;}
int main(int argc,char** argv){
    auto directory=pkt_test::temporary_directory("pkt-project-test-");
    try {
        fs::path dir=directory;
        auto p=lan();Simulator sim(p.snapshot());check(ping(sim,0,1),"new native LAN cannot exchange packets");
        auto revision=p.revision();rejects([&]{p.connect(0,0,2,2,CableKind::Straight);},"occupied port accepted another cable");check(p.revision()==revision,"failed edit modified project");
        rejects([&]{p.connect(0,1,2,2,CableKind::Fiber);},"incompatible media accepted");
        auto saved=dir/"round trip.netsim";p.save(saved.string());check(!p.dirty(),"save did not clear dirty flag");
        NetworkProject q;q.open(saved.string());check(encode_project(q.document(),q.name())==encode_project(p.document(),p.name()),"native round trip changed fields");
        Simulator restored(q.snapshot());check(ping(restored,0,1),"saved network no longer simulates");
        auto simulation_revision=q.simulation_revision();q.move_device(0,99,88,false);check(q.simulation_revision()==simulation_revision,"moving a device unnecessarily reset traffic");
        q.undo();check(q.snapshot().devices[0].position==p.snapshot().devices[0].position,"undo did not restore position");q.redo();check(q.snapshot().devices[0].position->first==99,"redo lost position");
        q.remove_device(2);check(q.snapshot().devices.size()==2 && q.snapshot().links.empty(),"device removal left dangling cables");q.undo();check(q.snapshot().links.size()==2,"undo did not restore device cables");
        q.disconnect(0);check(!q.ports(0)[0].occupied,"removing cable did not free its port");q.undo();
        Port settings=q.snapshot().devices[0].ports[0];settings.ip="192.168.1.200";settings.subnet="255.255.255.0";q.update_port(0,0,settings);
        Simulator updated(q.snapshot());check(updated.net().devices[0].ifaces[0].ip.str()==settings.ip && ping(updated,0,1),"port edit did not affect simulation");
        settings.ip="999.1.2.3";rejects([&]{q.update_port(0,0,settings);},"invalid IPv4 address accepted");
        auto before=encode_project(q.document(),q.name());std::ofstream(dir/"broken.netsim")<<"<NETSIM version='99'/>";
        rejects([&]{q.open((dir/"broken.netsim").string());},"unsupported format version accepted");check(encode_project(q.document(),q.name())==before,"failed open damaged current network");
        rejects([&]{q.save((dir/"source.pkt").string());},"native save can overwrite a PKT source");
        rejects([&]{decode_project("<NETSIM version='1'><snapshots><item><clusters><item><parent>0</parent></item></clusters></item></snapshots></NETSIM>");},"cyclic hierarchy accepted");
        NetworkProject cables;int r0=cables.add_device(DeviceTemplate::Router,0,0),r1=cables.add_device(DeviceTemplate::Router,200,0),host=cables.add_device(DeviceTemplate::PC,0,200);
        cables.connect(r0,2,r1,2,CableKind::Fiber);cables.connect(r0,3,r1,3,CableKind::SerialDCE);cables.connect(r0,4,r1,4,CableKind::SerialDTE);
        cables.connect(host,1,r0,5,CableKind::Console);Simulator wired(cables.snapshot());
        check(wired.net().links.size()==3 && cables.snapshot().links.size()==4,"console cable entered the IP forwarding graph");
        check(wired.net().links[0].delay_us==5 && wired.net().links[1].delay_us==1000,"fiber/serial physical delays not applied");
        Port a=cables.snapshot().devices[0].ports[3],b=cables.snapshot().devices[1].ports[3];a.ip="10.0.0.1";b.ip="10.0.0.2";a.subnet=b.subnet="255.255.255.252";
        cables.update_port(0,3,a);cables.update_port(1,3,b);Simulator serial(cables.snapshot());check(ping(serial,0,1),"serial cable cannot carry routed traffic");
        a=cables.snapshot().devices[0].ports[2];b=cables.snapshot().devices[1].ports[2];a.ip="10.0.1.1";b.ip="10.0.1.2";a.subnet=b.subnet="255.255.255.252";
        cables.update_port(0,2,a);cables.update_port(1,2,b);Simulator fiber(cables.snapshot());check(ping(fiber,0,1),"fiber cable cannot carry traffic");
        if(argc>1) {
            fs::path root=argv[1];
            for(const char* file:{"enterprise-network.pkt","4 Campus network design.pkt","4 Campus network design2.pkt","ptre_test.pkt","samples/smart-home.pkt"}) {
                if(!fs::exists(root/file)){std::cout<<"SKIP missing fixture: "<<file<<'\n';continue;}
                NetworkProject imported;imported.open((root/file).string());auto serialized=encode_project(imported.document(),imported.name());auto doc=decode_project(serialized);
                check(encode_project(doc,imported.name())==serialized,"imported PKT fields did not round trip");
                check(doc.payload==imported.document().payload,"original imported XML was not preserved");
                Simulator native(doc.snapshots[0]);native.start_dhcp_clients();native.run_for(1000000);
                std::cout<<"PASS import/native round trip: "<<file<<" ("<<doc.snapshots[0].devices.size()<<" devices, "<<doc.snapshots[0].images.size()<<" images)\n";
            }
            auto image=dir/"external.png";fs::copy_file(root/"assets/icons/router.png",image);
            NetworkProject images;images.document().snapshots[0].logical_background=image.string();images.save((dir/"images.netsim").string());fs::remove(image);
            NetworkProject portable;portable.open((dir/"images.netsim").string());check(portable.snapshot().images.size()==1 && !portable.snapshot().images[0].bytes.empty(),"external image was not bundled in native file");
        }
        if(argc>2){auto example=lan();example.save(argv[2]);}
        std::cout<<"PASS native LAN simulation, typed cables, serial/fiber traffic, console isolation, edits, undo/redo, atomic save, validation, portable assets\n";
        fs::remove_all(dir);
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";fs::remove_all(directory);return 1;}
}
