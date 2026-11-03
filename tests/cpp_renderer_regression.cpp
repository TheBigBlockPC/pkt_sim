#include "pkt_reader.h"
#include "pkt_renderer.h"
#include "pkt_gl.h"
#include <cstdio>
#include <stdexcept>
#include <string>
using namespace pkt;
static void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static Snapshot topology(){
    std::string xml=R"(<PACKETTRACER5><NETWORK><DEVICES>)";
    for(int i=0;i<2;++i) {
        std::string n=std::to_string(i);
        xml+="<DEVICE><ENGINE><TYPE>Pc</TYPE><NAME>PC"+n+"</NAME><SAVE_REF_ID>p"+n+"</SAVE_REF_ID><MODULE><PORT><TYPE>eCopperGigabitEthernet</TYPE><IP>192.0.2."+std::to_string(i+1)+"</IP><SUBNET>255.255.255.0</SUBNET><POWER>true</POWER></PORT></MODULE></ENGINE>";
        xml+="<WORKSPACE><LOGICAL><X>"+std::to_string(200+i*400)+"</X><Y>200</Y><DEVCLUSTERID>root</DEVCLUSTERID></LOGICAL><PHYSICAL>a,b,d"+n+"</PHYSICAL><PHYSICAL_CPUR><X>"+std::to_string(200+i*400)+"</X><Y>300</Y></PHYSICAL_CPUR></WORKSPACE></DEVICE>";
    }
    xml+=R"(</DEVICES><LINKS><LINK><TYPE>eCopper</TYPE><CABLE><TYPE>eStraightThrough</TYPE><FROM>p0</FROM><PORT>GigabitEthernet0</PORT><TO>p1</TO><PORT>GigabitEthernet0</PORT></CABLE></LINK></LINKS></NETWORK>
    <CLUSTERS><ROOTCLUSTER><CLUSTERID>root</CLUSTERID><NAME>Root</NAME><CLUSTER><CLUSTERID>child</CLUSTERID><NAME>Branch</NAME><X>800</X><Y>200</Y></CLUSTER></ROOTCLUSTER></CLUSTERS>
    <PHYSICALWORKSPACE><NODE><NAME>City</NAME><TYPE>1</TYPE><UUID_STR>a</UUID_STR><CHILDREN><NODE><NAME>Room</NAME><TYPE>3</TYPE><UUID_STR>b</UUID_STR><X>400</X><Y>300</Y><CHILDREN>
    <NODE><NAME>PC0</NAME><TYPE>6</TYPE><UUID_STR>d0</UUID_STR><X>200</X><Y>300</Y></NODE>
    <NODE><NAME>PC1</NAME><TYPE>6</TYPE><UUID_STR>d1</UUID_STR><X>600</X><Y>300</Y></NODE>
    </CHILDREN></NODE></CHILDREN></NODE></PHYSICALWORKSPACE></PACKETTRACER5>)";
    return decode(std::vector<uint8_t>(xml.begin(),xml.end())).snapshots.at(0);
}
int main(int argc,char** argv){
    try {
        auto snap=topology();Simulator sim(snap);PktRenderer r;
        check(r.init("Renderer regression",1600,950),"GL initialization failed");
        r.set_scene(sim.net(),snap);r.set_mode(PktRenderer::Mode::Paused);
        r.frame(sim,.01);r.swap();
        check(r.texture_count()==11,"generic PNG icons failed to upload");
        check(sim.send_icmp(0,1)==1,"cannot initiate ping");
        check(sim.events().back().from_iface==0 && sim.events().back().to_iface==1000,"broadcast lacks exact physical endpoints");
        r.frame(sim,0);r.swap();check(r.active_packets()==1,"initial ARP was not visualized");
        auto events=sim.events().size();auto now=sim.now();
        r.frame(sim,10);r.swap();check(sim.events().size()==events && sim.now()==now && r.active_packets()==1,"pause advanced packets");
        r.set_hop_seconds(30);r.set_mode(PktRenderer::Mode::Follow);
        // Initial frame remains visible; a new duration applies to subsequent hops.
        r.frame(sim,.5);r.swap();check(sim.now()==now,"receive ran before wire animation arrived");
        if(argc>2){r.frame(sim,0);check(r.grab_frame_bmp(argv[2]),"packet screenshot failed");r.swap();}
        r.step_once();r.frame(sim,0);r.swap();check(sim.now()>now,"single-step failed");
        for(int i=0;i<100;++i){r.set_mode(PktRenderer::Mode::Follow);r.frame(sim,1);r.swap();}
        bool delivered=false;for(auto& e:sim.events())if(e.type.find("delivered: ICMP echo reply")==0)delivered=true;
        // Long hops take >100 wall seconds across the ARP/echo exchange.
        for(int i=0;i<400 && !delivered;++i){r.frame(sim,1);r.swap();for(auto& e:sim.events())if(e.type.find("delivered: ICMP echo reply")==0)delivered=true;}
        check(delivered,"animated ping did not finish");
        r.set_mode(PktRenderer::Mode::Paused);r.set_physical_view(true);r.frame(sim,0);r.swap();
        double x,y;check(r.container_screen_pos(1,x,y),"physical child not visible");r.debug_click(x,y);
        check(r.location()==1,"click did not enter physical room");r.frame(sim,0);r.swap();
        check(r.device_screen_pos(1,x,y),"physical CPUR device missing");r.debug_click(x,y);check(r.selected_device()==1,"physical device picking failed");
        r.set_physical_view(false);r.frame(sim,0);r.swap();
        check(r.container_screen_pos(1,x,y),"logical child not visible");r.debug_click(x,y);check(r.cluster()==1,"click did not enter logical cluster");
        r.enter_cluster(0);sim.reset();r.frame(sim,0);r.swap();check(r.active_packets()==0,"reset retained stale animations");
        sim.reset();r.set_scene(sim.net(),snap);r.set_mode(PktRenderer::Mode::Follow);r.set_hop_seconds(.1f);
        for(int i=0;i<600;++i)check(sim.send_icmp(0,1)==1,"concurrent playback send failed");
        int frames=0;
        for(;frames<100;++frames){
            r.frame(sim,.15);r.swap();
            if(frames==2)check(r.active_packets()==600,"concurrent wire animations were truncated");
            if(sim.idle())break;
        }
        size_t delivered_count=0;
        for(auto& e:sim.events())if(e.type.rfind("delivered: ICMP echo reply",0)==0)++delivered_count;
        check(delivered_count==600 && frames<30,"simultaneous traffic was serialized or dropped by playback");
        std::printf("PASS 600 concurrent packets animated in %d frames\n",frames+1);
        // Reset can produce the same log size before the next frame.
        sim.reset();sim.send_icmp(0,1);r.frame(sim,0);r.swap();
        sim.reset();sim.send_icmp(0,1);r.frame(sim,0);r.swap();
        check(r.active_packets()==1,"same-length reset retained stale packet animations");
        check(glGetError()==GL_NO_ERROR,"OpenGL reported an error");
        if(argc>1){
            auto doc=load(argv[1]);check(doc.snapshots[0].images.size()==59,"downloaded sample image count changed");
            Simulator sample(doc.snapshots[0]);r.set_scene(sample.net(),doc.snapshots[0],argv[1]);r.frame(sample,0);r.swap();
            check(r.texture_count()==70,"not all 59 embedded PNGs decoded");
            check(r.wire_count()==11,"viewer discarded saved IoT cables unsupported by the network simulator");
            check(r.background_loaded(),"embedded Windows-path background did not resolve");
            auto packaged=decode_ptre(encode_ptre(doc,"Packaged Smart Home"));
            Simulator portable(packaged.snapshots[0]);r.set_scene(portable.net(),packaged.snapshots[0]);r.frame(portable,0);r.swap();
            check(r.texture_count()==70,"packaged image bytes did not upload");
            check(r.background_loaded(),"packaging broke background references");
        }
        std::puts("PASS: OpenGL textures, physical/logical navigation and picking, broadcast endpoints, pause, step, slow delivery, reset, embedded sample");
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
