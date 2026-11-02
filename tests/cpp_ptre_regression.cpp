#include "pkt_project.h"
#include "pkt_sim.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "temporary_directory.h"
using namespace pkt;
namespace fs=std::filesystem;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>static void rejects(F f,const char* why){try{f();}catch(const std::exception&){return;}throw std::runtime_error(why);}
static void write(const fs::path& path,const std::string& bytes){std::ofstream f(path,std::ios::binary);f.write(bytes.data(),bytes.size());check(bool(f),"test write failed");}
static std::string read(const fs::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv) {
    if(argc==4 && std::string(argv[1])=="--roundtrip") {
        try{NetworkProject p;p.open(argv[2]);p.save(argv[3]);return 0;}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
    }
    auto directory=pkt_test::temporary_directory("pkt-ptre-test-");
    try {
        fs::path dir=directory;
        NetworkProject p;p.create("Package \"test\" — network\n");
        int a=p.add_device(DeviceTemplate::PC,100,100),b=p.add_device(DeviceTemplate::PC,300,100);
        p.connect(a,0,b,0,CableKind::CrossOver);
        auto original=encode_project(p.document(),p.name());auto bytes=encode_ptre(p.document(),p.name());auto files=decode_zip(bytes);
        for(const char* entry:{"manifest.json","network.netsim","assets/images/","assets/icons/","assets/backgrounds/","machines/","extensions/"})check(files.count(entry),"missing required archive entry");
        std::string name;auto document=decode_ptre(bytes,&name);
        check(name==p.name() && encode_project(document,name)==original,"package changed native model or title");
        auto mixed=p.document();auto& workspace=mixed.snapshots[0];
        workspace.images.push_back({"C:\\images\\background.png",{1,2,3}});workspace.logical_background="C:/images/background.png";
        auto normalized=decode_ptre(encode_ptre(mixed,"mixed separators"));
        check(normalized.snapshots[0].logical_background==normalized.snapshots[0].images[0].path,"packaging broke normalized image references");
        files["machines/future/disk.dat"]=std::string("VM\0data",7);files["extensions/vendor/config.json"]="{\"enabled\":true}";
        files["assets/images/unreferenced.bin"]="keep me";
        files["manifest.json"]="{\"format\":\"ptre\",\"version\":1,\"network\":\"network.netsim\",\"future\":{\"nested\":[null,true,1.2e-3,\"\\ud83d\\ude80\"]}}";
        auto path=dir/"network.PTRE";write(path,encode_zip(files));p.open(path.string());
        p.move_device(0,222,333,false);p.save(path.string());
        auto saved=decode_zip(read(path));
        for(const char* entry:{"machines/future/disk.dat","extensions/vendor/config.json","assets/images/unreferenced.bin"})check(saved.at(entry)==files.at(entry),"ancillary bytes lost on save");
        check(saved.at("manifest.json").find("\"future\"")!=std::string::npos,"unknown metadata lost");
        NetworkProject q;q.open(path.string());check(q.snapshot().devices[0].position->first==222,"edit lost on package save");
        Simulator sim(q.snapshot());check(sim.send_icmp(0,1)==1,"restored network cannot send ping");sim.run_for(1000000);
        bool delivered=false;for(const auto& event:sim.events())if(event.type.rfind("delivered: ICMP echo reply",0)==0)delivered=true;check(delivered,"packaged LAN cannot exchange packets");
        q.move_device(0,444,555,false);auto before=encode_project(q.document(),q.name());auto revision=q.revision();auto previous=q.path();
        auto bad=[&](ProjectFiles invalid){auto file=dir/"broken.ptre";write(file,encode_zip(invalid));rejects([&]{q.open(file.string());},"invalid package accepted");check(encode_project(q.document(),q.name())==before && q.revision()==revision && q.path()==previous && q.dirty(),"failed open modified active project");};
        auto invalid=files;invalid.erase("network.netsim");bad(invalid);
        invalid=files;invalid.erase("manifest.json");bad(invalid);
        for(const char* json:{"{}","[]","{","{\"format\":\"ptre\",\"version\":2,\"network\":\"network.netsim\"}","{\"format\":\"ptre\",\"version\":1,\"version\":1,\"network\":\"network.netsim\"}","{\"format\":\"ptre\",\"version\":1,\"network\":\"../network.netsim\"}"}){invalid=files;invalid["manifest.json"]=json;bad(invalid);}
        rejects([&]{q.save((dir/"missing"/"fail.ptre").string());},"save to missing directory succeeded");check(q.dirty() && q.path()==previous && q.revision()==revision,"failed save changed state");
        for(const char* path:{"../escape","/absolute","assets/../../escape","assets\\escape","C:/escape","assets//image","./manifest.json"})rejects([&]{encode_zip({{path,"bad"}});},"unsafe ZIP path accepted");
        auto truncated=bytes.substr(0,bytes.size()-1);rejects([&]{decode_ptre(truncated);},"truncated ZIP accepted");
        auto corrupt=encode_zip({{"x","123456789"}});corrupt[31]^=1;rejects([&]{decode_zip(corrupt);},"CRC corruption accepted");
        for(const char* fixture:{"enterprise-network.pkt","4 Campus network design.pkt","4 Campus network design2.pkt","ptre_test.pkt","samples/smart-home.pkt"})if(argc>1) {
            if(!fs::exists(fs::path(argv[1])/fixture)){std::cout<<"SKIP missing fixture: "<<fixture<<'\n';continue;}
            NetworkProject imported;imported.open((fs::path(argv[1])/fixture).string());
            auto copy=dir/"import.ptre";imported.save(copy.string());NetworkProject restored;restored.open(copy.string());
            check(restored.document().payload==imported.document().payload,"imported XML lost");
            check(restored.snapshot().devices.size()==imported.snapshot().devices.size() && restored.snapshot().links.size()==imported.snapshot().links.size(),"topology changed");
            const auto& old=imported.snapshot();const auto& current=restored.snapshot();
            check(current.images.size()>=old.images.size(),"image bank lost");
            for(size_t i=0;i<old.images.size();++i)check(old.images[i].bytes==current.images[i].bytes,"image bytes changed");
            for(const auto& image:current.images)check(image.path.rfind("assets/",0)==0,"image not externalized");
            Simulator native(current);native.start_dhcp_clients();native.run_for(1000000);
            std::cout<<"PASS PKT -> PTRE: "<<fixture<<" ("<<current.images.size()<<" images)\n";
        }
        if(argc>1) {
            auto image=dir/"external.png";fs::copy_file(fs::path(argv[1])/"assets/icons/router.png",image);
            NetworkProject assets;auto& s=assets.document().snapshots[0];s.logical_background=image.string();
            s.clusters[0].background_bytes={1,2,3,4};assets.add_device(DeviceTemplate::Router,0,0);s.devices[0].logical_icon=image.string();
            assets.save((dir/"assets.ptre").string());fs::remove(image);NetworkProject restored;restored.open((dir/"assets.ptre").string());
            check(restored.snapshot().images.size()==2,"external/inline images lost");
            check(!restored.snapshot().images[0].bytes.empty() && restored.snapshot().images[1].bytes==std::vector<uint8_t>({1,2,3,4}),"asset bytes lost");
            restored.save((dir/"assets.netsim").string());NetworkProject xml;xml.open((dir/"assets.netsim").string());
            check(encode_project(xml.document(),xml.name())==encode_project(restored.document(),restored.name()),"PTRE -> NETSIM export lost assets");
        }
        std::cout<<"PASS PTRE layout, metadata, edit/save, reserved contents, portable assets, simulation and malformed input\n";
        fs::remove_all(dir);
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';fs::remove_all(directory);return 1;}
}
