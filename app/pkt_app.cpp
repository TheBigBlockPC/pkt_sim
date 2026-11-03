// pkt_app — spec tasks 5+6 wiring: Document → Simulator → Renderer.
//
//   pkt_app [file.ptre|file.netsim|file.pkt|file.pka] [--smoke N] [--pick-test NAME] [--y-orient-test]
//                     [--screenshot PATH.bmp]
//
// --smoke N: render N frames headlessly (Xvfb) and exit 0 on success —
// CI-style verification that the GL/ImGui stack initializes and draws.
// --pick-test NAME: synthetic click on NAME's screen position must select it
//   (verifies the mouse input path end-to-end).
// --y-orient-test: a device with larger world Y must render lower on screen
//   (.pkt world coords are Y-down).
// --screenshot PATH: render a few frames and dump the framebuffer as a 24-bit
//   BMP (visual UI check under Xvfb).

#include "pkt_reader.h"
#include "pkt_renderer.h"
#include "pkt_sim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    std::string path;
    std::string example_id;
    bool list_examples=false;
    int first_option=1;
    if(argc>1 && argv[1][0]!='-'){path=argv[1];first_option=2;}
    int smoke = -1;
    std::string pick_name;
    bool y_orient = false;
    std::string screenshot, location, send_src, send_dst;
    bool physical=false, three_d=false, follow=false, file_dialog=false;
    double fixed_dt=-1;
    float hop=1.2f;
    int screenshot_frames=6;
    for (int i = first_option; i < argc; ++i) {
        if(std::strcmp(argv[i],"--example")==0 && i+1<argc)example_id=argv[++i];
        else if(std::strcmp(argv[i],"--list-examples")==0)list_examples=true;
        else if(std::strcmp(argv[i],"--file-dialog")==0)file_dialog=true;
        else if(std::strcmp(argv[i],"--physical")==0)physical=true;
        else if(std::strcmp(argv[i],"--3d")==0){physical=true;three_d=true;}
        else if(std::strcmp(argv[i],"--location")==0 && i+1<argc)location=argv[++i];
        else if(std::strcmp(argv[i],"--follow")==0)follow=true;
        else if(std::strcmp(argv[i],"--hop-seconds")==0 && i+1<argc)hop=std::atof(argv[++i]);
        else if(std::strcmp(argv[i],"--fixed-dt")==0 && i+1<argc)fixed_dt=std::atof(argv[++i]);
        else if(std::strcmp(argv[i],"--screenshot-frames")==0 && i+1<argc)screenshot_frames=std::atoi(argv[++i]);
        else if(std::strcmp(argv[i],"--send")==0 && i+2<argc){send_src=argv[++i];send_dst=argv[++i];}
        else if (std::strcmp(argv[i], "--smoke") == 0 && i + 1 < argc)
            smoke = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--pick-test") == 0 && i + 1 < argc)
            pick_name = argv[++i];
        else if (std::strcmp(argv[i], "--y-orient-test") == 0)
            y_orient = true;
        else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            screenshot = argv[++i];
    }
    if(list_examples){for(const auto& example:pkt::project_examples())std::printf("%s\t%s\n",example.id.c_str(),example.title.c_str());return 0;}
    if(!example_id.empty() && !path.empty()){std::fprintf(stderr,"Choose a network file or --example, not both.\n");return 2;}

    pkt::NetworkProject project;
    try{if(!path.empty())project.open(path);}
    catch(const std::exception& e){std::fprintf(stderr,"load failed: %s\n",e.what());return 1;}
    auto& doc=project.document();

    pkt::Simulator sim(doc.snapshots[0]);
    sim.start_dhcp_clients();
    pkt::PktRenderer r;
    std::string title = "pkt_sim — " + path;
    if (!r.init(title, 1600, 950)) {
        std::fprintf(stderr, "Renderer initialization failed: an OpenGL 3.3 Core driver and a graphical session are required.\n");
        return 1;
    }
    if(!example_id.empty()) {
        try {
            project.load_example(example_id,r.device_catalog());sim.build_from(project.snapshot());sim.start_dhcp_clients();
            if(pkt::project_example(example_id).physical_3d){physical=true;three_d=true;}
        }catch(const std::exception& error){std::fprintf(stderr,"example failed: %s\n",error.what());return 2;}
    }
    r.set_scene(sim.net(), doc.snapshots[0],path);
    r.set_project(project);
    if(file_dialog)r.choose_file();
    r.set_hop_seconds(hop);
    if(follow)r.set_mode(pkt::PktRenderer::Mode::Follow);
    if(physical)r.set_physical_view(true);
    if(!location.empty()) {
        int n=-1;for(const auto& p:doc.snapshots[0].physical.nodes)if(p.name==location){n=p.index;break;}
        if(n<0){std::fprintf(stderr,"Unknown physical location: %s\n",location.c_str());return 2;}
        r.enter_location(n);
    }
    if(three_d)r.set_3d_view(true);
    if(!send_src.empty()) {
        int a=sim.net().device_by_name(send_src),b=sim.net().device_by_name(send_dst);
        if(a<0 || b<0 || !sim.send_icmp(a,b)){std::fprintf(stderr,"Cannot send between requested endpoints\n");return 2;}
        r.set_mode(pkt::PktRenderer::Mode::Follow);
    }
    std::fprintf(stderr,
                 "pkt_app: %s (%s) — %zu devices, %zu links; sim t=0\n"
                 "controls: Full speed/Follow, Reset, Send packet, Inspect;\n"
                 "F=fit, P=physical, drag=pan, wheel=zoom\n",
                 path.c_str(), doc.profile.c_str(), sim.net().devices.size(),
                 sim.net().links.size());

    // headless input regression checks
    if (!pick_name.empty() || y_orient) {
        for (int i = 0; i < 3; ++i) { r.frame(sim); r.swap(); }
        int rc = 0;
        if (!pick_name.empty()) {
            int dev = sim.net().device_by_name(pick_name);
            double sx = 0, sy = 0;
            if (dev < 0 || !r.device_screen_pos(dev, sx, sy)) {
                std::fprintf(stderr, "pkt_app: pick-test FAIL (no device \"%s\")\n",
                             pick_name.c_str());
                rc = 1;
            } else {
                r.debug_click(sx, sy);
                int sel = r.selected_device();
                std::fprintf(stderr, "pkt_app: pick-test \"%s\" (dev %d) at (%.0f, %.0f) -> %s (selected %d)\n",
                             pick_name.c_str(), dev, sx, sy, sel == dev ? "PASS" : "FAIL", sel);
                if (sel != dev) rc = 1;
            }
        }
        if (y_orient) {
            const auto& devs = doc.snapshots[0].devices;
            int a = -1, b = -1;
            for (size_t i = 0; i < devs.size() && b < 0; ++i) {
                double visible_x,visible_y;
                if (!devs[i].position || !r.device_screen_pos(int(i),visible_x,visible_y)) continue;
                if (a < 0) a = (int)i;
                else if (std::fabs(devs[i].position->second -
                                   devs[a].position->second) > 1.0)
                    b = (int)i;
            }
            double ax = 0, ay = 0, bx = 0, by = 0;
            if (a < 0 || b < 0 || !r.device_screen_pos(a, ax, ay) ||
                !r.device_screen_pos(b, bx, by)) {
                std::fprintf(stderr, "pkt_app: y-orient-test FAIL (need two distinct Y)\n");
                rc = 1;
            } else {
                bool world_b_below = devs[b].position->second > devs[a].position->second;
                bool screen_b_below = by > ay;
                std::fprintf(stderr, "pkt_app: y-orient-test: world Y %.0f vs %.0f -> screen Y %.0f vs %.0f: %s\n",
                             devs[a].position->second, devs[b].position->second, ay, by,
                             (world_b_below == screen_b_below) ? "PASS" : "FAIL");
                if (world_b_below != screen_b_below) rc = 1;
            }
        }
        r.shutdown();
        return rc;
    }

    if (!screenshot.empty()) {
        for (int i = 0; i < std::max(0,screenshot_frames-1); ++i) { r.frame(sim,fixed_dt); r.swap(); } // warm-up frames
        r.frame(sim,fixed_dt);                                   // draw, don't swap
        bool ok = r.grab_frame_bmp(screenshot);
        std::fprintf(stderr, "pkt_app: screenshot %s: %s\n", screenshot.c_str(),
                     ok ? "ok" : "FAILED");
        r.shutdown();
        return ok ? 0 : 1;
    }

    int frames = 0;
    while (!r.should_close()) {
        r.frame(sim,fixed_dt);
        r.swap();
        if (smoke > 0 && ++frames >= smoke) {
            std::fprintf(stderr, "pkt_app: smoke ok (%d frames, t=%lld µs, %zu events)\n",
                         frames, (long long)sim.now(), sim.events().size());
            break;
        }
    }
    r.shutdown();
    return 0;
}
