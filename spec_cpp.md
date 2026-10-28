backup the current python implementation and port it to C++

tasks:
*   plan classes for the components to properly represent them in C++
*   port the pkt reader to C++ as a share object (.so)
*   add a renderer in opengl to render the UI (logical and physical view) and have that as .so too
*   build a deterministic event based network simulator that can simulate all 7 layers of the OSI model, that should be in a .so
*   add UI to reset the simulation, run it at full speed or follow the packets, if the simulations should follow the packets (slow mode) it should display the packet type and a log what it contains
*   add UI to send a packet from one host to the oither.

inspection features:
*   look at mac adress tables
*   look at NAT
*   look at the content of packets