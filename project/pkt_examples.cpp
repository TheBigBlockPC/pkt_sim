#include "pkt_project.h"
#include <algorithm>
#include <stdexcept>

namespace pkt {
const std::vector<ExampleInfo>& project_examples() {
    static const std::vector<ExampleInfo> examples={
        {"lan-services","LAN services and redundant links",
         "Two DHCP clients, a DNS/HTTP server and three switches with a redundant uplink.",
         {"Press Play to let both desktops obtain DHCP leases.","Send ICMP, DNS or HTTP from Desktop 1 to Web server. For DNS, query Web server.","Inspect learned MAC addresses and the amber standby link; use Follow to watch ARP and replies."},"Desktop 1","Web server"},
        {"vlan-campus","VLANs and router-on-a-stick",
         "A Catalyst switch carries Engineering and Design VLANs to a Cisco 1941 using an 802.1Q trunk.",
         {"Press Play; Engineering clients lease 10.10.0.x addresses and Design clients lease 10.20.0.x addresses.","Send a ping from Engineering 1 to Design 1 and inspect VLAN tags in the packet log.","Open switch/router properties to inspect access ports, trunk settings, subinterfaces and DHCP pools."},"Engineering 1","Design 1"},
        {"wireless-nat","Wi-Fi, DHCP and NAT",
         "Two wireless laptops and a wired desktop share a home gateway and an outside web server.",
         {"Press Play to obtain 192.168.10.x DHCP leases; Wi-Fi association uses the shared Atlas WiFi SSID.","Send HTTP or a ping from Laptop 1 to Internet server.","Inspect the gateway NAT table. In Physical > 3D, radio links have antennas and no physical cable."},"Laptop 1","Internet server"},
        {"coax-wan","Cable modems across a WAN",
         "Two routed networks connect through CM500/CM600 Ethernet-to-coax bridges and explicit static routes.",
         {"Send a ping or HTTP from Branch PC to Remote server.","Follow the path through both routers, Ethernet sockets and the coax link.","Inspect the modem panels and router static routes. DOCSIS provisioning and bandwidth negotiation are not modeled."},"Branch PC","Remote server"},
        {"rack-lab","Physical rack lab",
         "Two racks contain 1U switches, 2U routers and servers, with cross-rack routing, panel artwork and room decoration.",
         {"This example opens in Physical > 3D. Use RMB + WASD/QE to fly, or select a rack to inspect its equipment.","Send a ping or HTTP from Lab workstation to Rack web server; cables attach to the declared front/rear sockets.","Inspect the Cisco panels and Lua terminal. Try rack placement, cubes, materials and transform gizmos; save your changes to a new file."},"Lab workstation","Rack web server",true}
    };
    return examples;
}
const ExampleInfo& project_example(const std::string& id) {
    for(const auto& example:project_examples())if(example.id==id)return example;
    throw std::runtime_error("Unknown example: "+id);
}
namespace {
struct Builder {
    NetworkProject project;
    const DeviceCatalog& catalog;
    Device& device(int index){return project.document().snapshots[0].devices.at(index);}
    void name(int index,const std::string& value) {
        device(index).name=value;auto& physical=project.document().snapshots[0].physical;
        int node=physical.placements.at(index).node_index;if(node>=0)physical.nodes.at(node).name=value;
    }
    int add(DeviceTemplate type,const std::string& name,double x,double y,int container=-1) {
        int index=project.add_device(type,x,y,"root",container);this->name(index,name);return index;
    }
    int add(const std::string& id,const std::string& name,double x,double y,int container=-1) {
        auto found=std::find_if(catalog.devices.begin(),catalog.devices.end(),[&](const auto& d){return d->id==id;});
        if(found==catalog.devices.end())throw std::runtime_error("This example needs device package "+id+". Rebuild or restore assets/devices.");
        int index=project.add_device(*found,x,y,"root",container);this->name(index,name);return index;
    }
    void address(int index,int port,const std::string& ip,const std::string& gateway="",const std::string& mask="255.255.255.0") {
        auto settings=project.configured_port(index,port);settings.ip=ip;settings.subnet=mask;settings.gateway=gateway;settings.dhcp_enabled=false;
        project.update_port(index,port,settings);
    }
    void dhcp(int index,int port=0) {
        auto settings=project.configured_port(index,port);settings.ip.clear();settings.subnet.clear();settings.gateway.clear();settings.dhcp_enabled=true;
        project.update_port(index,port,settings);
    }
    void wire(int a,int ap,int b,int bp,CableKind type=CableKind::Straight){project.connect(a,ap,b,bp,type);}
    void config(int index,const std::vector<std::string>& lines){auto& d=device(index);project.update_device(index,d.name,true,d.ssid,lines);}
    void services(int index){device(index).dns_enabled=true;device(index).http_enabled=true;}
    int rack(const std::string& name,double x,double y) {
        auto& ws=project.document().snapshots[0].physical;PhysicalNode node;node.index=int(ws.nodes.size());node.name=name;node.kind="4";node.parent=0;
        node.uuid="example:"+name;node.uuid_path={ws.nodes[0].uuid,node.uuid};node.position={{x,y}};node.width=90;node.height=170;
        ws.nodes[0].children.push_back(node.index);ws.nodes.push_back(node);return node.index;
    }
};
void lan(Builder& b) {
    int a=b.add("cisco-2960-24tt-l","Access switch",300,250),c=b.add("cisco-2960-24tt-l","Distribution switch",600,100),d=b.add("cisco-2960-48tt-l","Server switch",600,400);
    int pc=b.add(DeviceTemplate::PC,"Desktop 1",100,100),pc2=b.add(DeviceTemplate::PC,"Desktop 2",100,400),server=b.add(DeviceTemplate::Server,"Web server",850,250);
    b.wire(a,24,c,24);b.wire(c,25,d,48);b.wire(d,49,a,25);b.wire(pc,0,a,0);b.wire(pc2,0,d,0);b.wire(server,0,c,0);
    b.address(server,0,"10.1.0.10");b.services(server);b.dhcp(pc);b.dhcp(pc2);
    b.device(server).dhcp_server_enabled=true;
    b.device(server).dhcp_pools.push_back({"10.1.0.0","255.255.255.0","10.1.0.100","10.1.0.150","","10.1.0.10"});
}
void vlans(Builder& b) {
    int router=b.add("cisco-1941","Campus router",500,100),sw=b.add("cisco-2960-24tt-l","Campus switch",500,280);
    b.config(router,{"interface GigabitEthernet0/0"," no ip address"," no shutdown","!",
        "interface GigabitEthernet0/0.10"," encapsulation dot1Q 10"," ip address 10.10.0.1 255.255.255.0","!",
        "interface GigabitEthernet0/0.20"," encapsulation dot1Q 20"," ip address 10.20.0.1 255.255.255.0","!",
        "ip dhcp pool ENGINEERING"," network 10.10.0.0 255.255.255.0"," default-router 10.10.0.1","!",
        "ip dhcp pool DESIGN"," network 10.20.0.0 255.255.255.0"," default-router 10.20.0.1","!"});
    std::vector<std::string> config={"interface GigabitEthernet0/1"," switchport mode trunk"," switchport trunk native vlan 99"," switchport trunk allowed vlan 10,20,99","!"};
    for(int i=0;i<4;++i) {
        const bool engineering=i<2;const auto name=std::string(engineering?"Engineering ":"Design ")+std::to_string(i%2+1);
        int host=b.add(DeviceTemplate::PC,name,180+(i%2)*600,400+(i/2)*180);b.dhcp(host);b.wire(host,0,sw,i);
        config.insert(config.end(),{"interface FastEthernet0/"+std::to_string(i+1)," switchport mode access"," switchport access vlan "+std::string(engineering?"10":"20"),"!"});
    }
    b.config(sw,config);b.device(sw).vlans={{10,"Engineering","example",false},{20,"Design","example",false},{99,"Native trunk","example",false}};
    b.wire(router,0,sw,24);
}
void wireless(Builder& b) {
    int home=b.add(DeviceTemplate::Router,"Home gateway",500,250);
    auto& gateway=b.device(home);gateway.kind="HomeGateway";gateway.model="Generic home gateway";gateway.ports.clear();
    for(const auto& name:{"Internet","LAN1","LAN2","LAN3","LAN4"}){Port port;port.name=name;port.kind="eCopperGigabitEthernet";port.power="true";gateway.ports.push_back(port);}
    gateway.ssid="Atlas WiFi";gateway.lan_ip="192.168.10.1";gateway.lan_subnet="255.255.255.0";
    gateway.internet_ip="198.51.100.1";gateway.internet_subnet="255.255.255.252";gateway.dhcp_server_enabled=true;
    gateway.dhcp_pools.push_back({"192.168.10.0","255.255.255.0","192.168.10.100","192.168.10.150","192.168.10.1","198.51.100.2"});
    int server=b.add(DeviceTemplate::Server,"Internet server",850,250);b.address(server,0,"198.51.100.2","198.51.100.1","255.255.255.252");b.services(server);b.wire(home,0,server,0);
    int access=b.add(DeviceTemplate::AccessPoint,"Wi-Fi access point",350,150);b.device(access).ssid="Atlas WiFi";b.wire(home,1,access,0);
    for(int i=0;i<2;++i) {
        int laptop=b.add(DeviceTemplate::Laptop,"Laptop "+std::to_string(i+1),160,120+i*300);b.device(laptop).ssid="Atlas WiFi";
        auto settings=b.project.configured_port(laptop,0);settings.ip.clear();settings.power="false";b.project.update_port(laptop,0,settings);b.dhcp(laptop,1);
    }
    int desktop=b.add(DeviceTemplate::PC,"Wired desktop",500,480);b.dhcp(desktop);b.wire(home,2,desktop,0);
}
void wan(Builder& b) {
    int left=b.add("cisco-1941","Branch router",300,200),right=b.add("cisco-2911","Remote router",750,200);
    int a=b.add("netgear-cm500","Branch modem",450,350),c=b.add("netgear-cm600","Remote modem",600,350);
    int pc=b.add(DeviceTemplate::PC,"Branch PC",100,200),server=b.add(DeviceTemplate::Server,"Remote server",950,200);
    b.address(pc,0,"10.30.0.10","10.30.0.1");b.address(server,0,"10.40.0.10","10.40.0.1");b.services(server);
    b.address(left,0,"10.30.0.1");b.address(right,0,"10.40.0.1");b.address(left,1,"192.0.2.1","","255.255.255.252");b.address(right,1,"192.0.2.2","","255.255.255.252");
    b.project.add_static_route(left,"10.40.0.0","255.255.255.0","192.0.2.2");b.project.add_static_route(right,"10.30.0.0","255.255.255.0","192.0.2.1");
    b.wire(pc,0,left,0);b.wire(left,1,a,0);b.wire(a,1,c,1,CableKind::Coax);b.wire(c,0,right,1);b.wire(right,0,server,0);
}
void racks(Builder& b) {
    int left=b.rack("Rack A",250,250),right=b.rack("Rack B",650,250);
    int a=b.add("cisco-2960-24tt-l","Rack A switch",250,70,left),r=b.add("cisco-1941","Rack A router",250,166,left);
    int c=b.add("cisco-2960-48tt-l","Rack B switch",650,70,right),s=b.add("cisco-2911","Rack B router",650,166,right);
    int pc=b.add(DeviceTemplate::PC,"Lab workstation",100,500),server=b.add(DeviceTemplate::Server,"Rack web server",650,326,right);
    b.address(pc,0,"10.50.0.10","10.50.0.1");b.address(server,0,"10.60.0.10","10.60.0.1");b.services(server);
    b.address(r,0,"10.50.0.1");b.address(s,0,"10.60.0.1");b.address(r,1,"192.0.2.5","","255.255.255.252");b.address(s,1,"192.0.2.6","","255.255.255.252");
    b.project.add_static_route(r,"10.60.0.0","255.255.255.0","192.0.2.6");b.project.add_static_route(s,"10.50.0.0","255.255.255.0","192.0.2.5");
    b.wire(pc,0,a,0);b.wire(a,24,r,0);b.wire(r,1,s,1);b.wire(s,0,c,48);b.wire(c,0,server,0);
    b.project.set_floor_texture("native:lab","wood");
    Transform3D table;table.position={4.5,-4,.45};table.scale={1.8,.8,.12};b.project.add_scene_cube("native:lab",table);
    auto cube=b.project.physical_scene().cubes.back();cube.name="Workbench";cube.texture="wood";b.project.update_scene_cube(cube);
    Transform3D divider;divider.position={4.5,-2.5,.65};divider.scale={.08,2.2,1.3};divider.rotation[2]=15;
    b.project.add_scene_cube("native:lab",divider);cube=b.project.physical_scene().cubes.back();cube.name="Room divider";cube.texture="metal";b.project.update_scene_cube(cube);
}
}
void NetworkProject::load_example(const std::string& id,const DeviceCatalog& catalog) {
    const auto& info=project_example(id);Builder builder{NetworkProject(),catalog};builder.project.create(info.title);
    if(id=="lan-services")lan(builder);
    else if(id=="vlan-campus")vlans(builder);
    else if(id=="wireless-nat")wireless(builder);
    else if(id=="coax-wan")wan(builder);
    else if(id=="rack-lab")racks(builder);
    // Commit only after generation and ordinary native validation both succeed.
    (void)encode_project(builder.project.document_,info.title);
    document_=std::move(builder.project.document_);scene_=std::move(builder.project.scene_);name_=info.title;
    path_.clear();asset_source_.clear();package_files_.clear();example_id_=id;dirty_=false;undo_.clear();redo_.clear();
    ++revision_;++simulation_revision_;++asset_revision_;
}
}
