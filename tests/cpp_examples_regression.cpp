#include "pkt_project.h"
#include "pkt_sim.h"
#include "temporary_directory.h"
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F> static void rejects(F f,const char* message){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,message);}
static bool event(const Simulator& sim,size_t first,const std::string& contains){for(size_t i=first;i<sim.events().size();++i)if((sim.events()[i].type+sim.events()[i].detail).find(contains)!=std::string::npos)return true;return false;}
int main(int argc,char** argv)try {
    check(argc==2,"expected device catalog");DeviceCatalog catalog;catalog.load(argv[1]);check(catalog.devices.size()==6,"missing catalog");
    auto temporary=pkt_test::temporary_directory("pkt-examples-");struct Cleanup{fs::path path;~Cleanup(){std::error_code e;fs::remove_all(path,e);}} cleanup{temporary};
    for(const auto& example:project_examples()) {
        NetworkProject project;project.load_example(example.id,catalog);
        check(project.is_example() && !project.dirty() && project.path().empty() && !project.can_undo(),"example is not a fresh unsaved copy");
        const auto baseline=encode_project(project.document(),project.name());
        NetworkProject repeated;repeated.load_example(example.id,catalog);check(encode_project(repeated.document(),repeated.name())==baseline,"example generation is nondeterministic");
        NetworkProject edited;edited.load_example(example.id,catalog);
        int added=edited.add_device(DeviceTemplate::PC,0,0);edited.move_device(added,10,20,false);
        edited.update_device(added,"Changed",false,"",{});edited.remove_device(added);
        const auto deleted=encode_project(edited.document(),edited.name());
        check(edited.dirty() && edited.can_undo() && edited.path().empty(),"example copy rejected edits or acquired an original path");
        edited.undo();check(edited.snapshot().devices.back().name=="Changed","example deletion did not undo");
        edited.redo();check(encode_project(edited.document(),edited.name())==deleted,"example deletion did not redo");
        const auto cubes=edited.physical_scene().cubes.size();Transform3D transform;edited.add_scene_cube("native:lab",transform);
        check(edited.physical_scene().cubes.size()==cubes+1,"example rejected scene edit");edited.undo();
        check(edited.physical_scene().cubes.size()==cubes,"example scene edit did not undo");
        Simulator sim(project.snapshot());sim.start_dhcp_clients();sim.run_for(1000000);
        const int a=sim.net().device_by_name(example.source),b=sim.net().device_by_name(example.target);
        check(a>=0 && b>=0,"suggested packet endpoints missing");
        auto first=sim.events().size();check(sim.send_icmp(a,b)==1,"example ping could not start");sim.run_for(1000000);check(event(sim,first,"delivered: ICMP echo reply"),"suggested example ping failed");
        if(example.id!="vlan-campus") {
            first=sim.events().size();check(sim.send_http(a,b)==1,"example HTTP could not start");sim.run_for(1000000);
            if(!event(sim,first,"HTTP/1.1 200 OK"))for(size_t i=first;i<sim.events().size();++i)std::cerr<<sim.events()[i].type<<": "<<sim.events()[i].src<<" -> "<<sim.events()[i].dst<<'\n';
            check(event(sim,first,"HTTP/1.1 200 OK"),"example HTTP did not return 200");
        }
        if(example.id=="lan-services" || example.id=="wireless-nat") {
            first=sim.events().size();check(sim.send_dns(a,b,example.target)==1,"example DNS could not start");sim.run_for(1000000);check(event(sim,first,"DNS answer"),"example DNS failed");
        }
        if(example.id=="lan-services") {bool blocked=false;for(const auto& d:sim.net().devices)for(const auto& p:d.ifaces)blocked=blocked || !p.blocked_vlans.empty();check(blocked,"redundant link did not demonstrate a standby path");}
        if(example.id=="vlan-campus") {check(sim.net().devices[a].ifaces[0].ip.str().rfind("10.10.",0)==0 && sim.net().devices[b].ifaces[0].ip.str().rfind("10.20.",0)==0,"DHCP pools did not follow VLANs");bool tagged=false;for(const auto& e:sim.events())tagged=tagged || e.pkt.vlan_tag==10 || e.pkt.vlan_tag==20;check(tagged,"VLAN example did not show tags");}
        if(example.id=="wireless-nat") {
            int gateway=sim.net().device_by_name("Home gateway"),second=sim.net().device_by_name("Laptop 2");
            check(!sim.nat_table(gateway).empty(),"wireless example did not create NAT");check(sim.net().links.size()==5,"wireless clients did not associate");
            first=sim.events().size();check(sim.send_icmp(second,b)==1 && sim.send_http(second,b)==1,"second NAT client could not start traffic");sim.run_for(1000000);
            bool second_reply=false,second_http=false;
            for(size_t i=first;i<sim.events().size();++i)if(sim.events()[i].src.rfind("Laptop 2",0)==0) {
                second_reply=second_reply || sim.events()[i].type.rfind("delivered: ICMP echo reply",0)==0;
                second_http=second_http || sim.events()[i].type.find("HTTP/1.1 200 OK")!=std::string::npos;
            }
            check(second_reply && second_http,"NAT confused inside clients or changed a TCP flow's mapping");
            size_t tcp_entries=0;for(const auto& entry:sim.nat_table(gateway))if(entry.protocol==6){++tcp_entries;check(entry.packets>3,"TCP mapping was not reused");}
            check(tcp_entries==2,"NAT allocated a fresh mapping per TCP packet");
        }
        if(example.id=="rack-lab")check(project.physical_scene().cubes.size()==2 && rack_container(project.snapshot(),0)>=0,"rack example lost scene or placement");
        rejects([&]{project.load_example("unknown-example",catalog);},"unknown example accepted");check(encode_project(project.document(),project.name())==baseline,"failed generation replaced active example");
        project.add_device(DeviceTemplate::PC,900,900);const auto modified=encode_project(project.document(),project.name());
        rejects([&]{project.save((temporary/"missing"/"copy.ptre").string());},"save into missing directory unexpectedly succeeded");
        check(project.is_example() && project.path().empty() && project.dirty() && encode_project(project.document(),project.name())==modified,"failed save lost example edits");
        auto copy=temporary/(example.id+".ptre");project.save(copy.string());check(!project.is_example() && !project.dirty(),"saved copy retained example identity or dirty state");
        NetworkProject reopened;reopened.open(copy.string());check(!reopened.is_example() && encode_project(reopened.document(),reopened.name())==modified,"saved example copy lost edits on reopen");
        reopened.add_device(DeviceTemplate::PC,950,950);reopened.save(copy.string());NetworkProject saved_again;saved_again.open(copy.string());
        check(saved_again.snapshot().devices.size()==project.snapshot().devices.size()+1,"subsequent save did not update the user's copy");
        project.load_example(example.id,catalog);check(encode_project(project.document(),project.name())==baseline,"reload did not restore untouched generated example");
        std::cout<<"PASS "<<example.id<<": generation, live protocols, edit/undo/redo, copy/save/reopen, pristine reload\n";
    }
    return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
