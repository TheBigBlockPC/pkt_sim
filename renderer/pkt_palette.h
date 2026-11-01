#pragma once
#include "pkt_sim.h"
namespace pkt {
struct PacketColor { float r,g,b; };
inline PacketColor packet_color(const PacketEvent& e) {
    if(e.type.rfind("drop:",0)==0 || e.type.rfind("send:",0)==0)return {1,.3f,.34f};
    if(e.type.rfind("delivered:",0)==0)return {.35f,1,.56f};
    if(e.pkt.ethertype==0x806)return {1,.74f,.22f};
    if(e.pkt.l4_dst==67 || e.pkt.l4_dst==68)return {.77f,.5f,1};
    if(e.pkt.l4_dst==53 || e.pkt.l4_src==53)return {.2f,.94f,.78f};
    if(e.pkt.proto==1)return {.2f,.8f,1};
    if(e.pkt.proto==6)return {.4f,.58f,1};
    return {1,.5f,.77f};
}
}
