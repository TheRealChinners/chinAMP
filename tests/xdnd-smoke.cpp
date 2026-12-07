#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <unistd.h>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <chrono>
#include <thread>
#include <vector>
#include <iostream>
using namespace std::chrono_literals;
static Window locate(Display* d,Window root,const char* text) {
    char* name=nullptr;
    if(XFetchName(d,root,&name)&&name) {
        bool found=std::strstr(name,text)!=nullptr;XFree(name);
        if(found){
            XWindowAttributes attrs{};
            if(XGetWindowAttributes(d,root,&attrs)&&attrs.map_state==IsViewable)return root;
        }
    }
    Window r,p,*kids=nullptr;unsigned int n=0;
    if(XQueryTree(d,root,&r,&p,&kids,&n)) {
        for(unsigned int i=0;i<n;i++){
            Window hit=locate(d,kids[i],text);
            if(hit){if(kids)XFree(kids);return hit;}
        }
        if(kids)XFree(kids);
    }
    return None;
}
static void send(Display* d,Window target,Atom type,long src,long a=0,long b=0,long c=0,long e=0) {
    XEvent m{};m.xclient.type=ClientMessage;m.xclient.display=d;
    m.xclient.window=target;m.xclient.message_type=type;m.xclient.format=32;
    m.xclient.data.l[0]=src;m.xclient.data.l[1]=a;m.xclient.data.l[2]=b;
    m.xclient.data.l[3]=c;m.xclient.data.l[4]=e;
    XSendEvent(d,target,False,NoEventMask,&m);XFlush(d);
}
static XErrorHandler default_x_error;
static int handle_x_error(Display* d,XErrorEvent* event) {
    // SDL can destroy a temporary window while we walk the X11 window tree.
    if(event->error_code==BadWindow)return 0;
    return default_x_error(d,event);
}
int main(int argc,char** argv) {
    if(argc<2||argc>3)return 2;
    const std::string mode=argc==3?argv[2]:"";
    const bool docked=mode=="--docked";
    Display* d=XOpenDisplay(nullptr);
    if(!d)return 3;
    default_x_error=XSetErrorHandler(handle_x_error);
    Window root=DefaultRootWindow(d),target=None,main=None;
    for(int i=0;i<40;i++){
        target=locate(d,root,"chinAMP - Playlist");
        main=locate(d,root,"chinAMP - Player");
        if(target&&main)break;
        std::this_thread::sleep_for(100ms);
    }
    if(!target||!main){std::cerr<<"No player windows\n";return 4;}
    if(docked){
        XEvent link{};
        link.xbutton.type=ButtonPress;
        link.xbutton.display=d;
        link.xbutton.window=main;
        link.xbutton.button=1;
        link.xbutton.x=490;
        link.xbutton.y=13;
        XSendEvent(d,main,False,ButtonPressMask,&link);
        XFlush(d);
        target=None;
        for(int i=0;i<40&&!target;++i){
            target=locate(d,main,"chinAMP - Playlist");
            if(!target)std::this_thread::sleep_for(100ms);
        }
        if(!target){std::cerr<<"No embedded playlist\n";return 4;}
    }
    const Window playlist=target;
    Window hovered=playlist;
    if(mode=="--player")hovered=target=main;
    if(mode=="--grouped-playlist")target=main;
    if(mode=="--equalizer")hovered=target=locate(d,root,"chinAMP - Equalizer");
    if(mode=="--scopes"){
        XEvent show{};
        show.xbutton.type=ButtonPress;
        show.xbutton.display=d;
        show.xbutton.window=main;
        show.xbutton.button=1;
        show.xbutton.x=250;
        show.xbutton.y=134;
        XSendEvent(d,main,False,ButtonPressMask,&show);
        XFlush(d);
        for(int i=0;i<40;++i){
            hovered=target=locate(d,root,"chinAMP - Channel scopes");
            if(target)break;
            std::this_thread::sleep_for(100ms);
        }
    }
    if(!target){std::cerr<<"No drop target\n";return 4;}
    Atom aware=XInternAtom(d,"XdndAware",False);
    Atom typ;int fmt;unsigned long count,left;unsigned char* ptr=nullptr;
    if(XGetWindowProperty(d,target,aware,0,1,False,XA_ATOM,
        &typ,&fmt,&count,&left,&ptr)!=Success||count!=1){std::cerr<<"XDND not advertised\n";return 5;}
    if(ptr)XFree(ptr);
    Window source=XCreateSimpleWindow(d,root,20,20,40,40,0,0,0);
    XSelectInput(d,source,StructureNotifyMask);
    Atom enter=XInternAtom(d,"XdndEnter",False);
    Atom position=XInternAtom(d,"XdndPosition",False);
    Atom status=XInternAtom(d,"XdndStatus",False);
    Atom drop=XInternAtom(d,"XdndDrop",False);
    Atom finished=XInternAtom(d,"XdndFinished",False);
    Atom selection=XInternAtom(d,"XdndSelection",False);
    Atom uri=XInternAtom(d,"text/uri-list",False);
    Atom copy=XInternAtom(d,"XdndActionCopy",False);
    XSetSelectionOwner(d,selection,source,CurrentTime);
    send(d,target,enter,source,5L<<24,uri,0,0);
    Window child=0;
    int x=0,y=0;
    XTranslateCoordinates(d,hovered,root,35,65,&x,&y,&child);
    const auto packed=uint32_t(uint16_t(x))<<16|uint16_t(y);
    send(d,target,position,source,0,long(packed),0,copy);
    bool got_status=false,got_request=false,got_done=false;
    std::string url="file://";
    for(char c:std::string(argv[1]))url+=c==' '?"%20":std::string(1,c);
    url+="\r\n";
    auto deadline=std::chrono::steady_clock::now()+6s;
    while(std::chrono::steady_clock::now()<deadline&&!got_done){
        while(XPending(d)) {
            XEvent e{};XNextEvent(d,&e);
            if(e.type==ClientMessage&&e.xclient.message_type==status){
                if(!(e.xclient.data.l[1]&1)){std::cerr<<"Drop rejected\n";return 6;}
                got_status=true;
                send(d,target,drop,source,0,CurrentTime,0,0);
            } else if(e.type==SelectionRequest){
                got_request=true;
                const auto& sr=e.xselectionrequest;
                XChangeProperty(d,sr.requestor,sr.property,uri,8,PropModeReplace,
                               reinterpret_cast<const unsigned char*>(url.data()),int(url.size()));
                XEvent ack{};ack.xselection.type=SelectionNotify;ack.xselection.display=d;
                ack.xselection.requestor=sr.requestor;ack.xselection.selection=sr.selection;
                ack.xselection.target=sr.target;ack.xselection.property=sr.property;
                ack.xselection.time=sr.time;
                XSendEvent(d,sr.requestor,False,NoEventMask,&ack);XFlush(d);
            } else if(e.type==ClientMessage&&e.xclient.message_type==finished) {
                got_done=(e.xclient.data.l[1]&1)!=0;
            }
        }
        std::this_thread::sleep_for(8ms);
    }
    if(!got_status||!got_request||!got_done) {
        std::cerr<<"Handshake incomplete "<<got_status<<got_request<<got_done<<"\n";return 7;
    }
    // Let the audio clock distinguish a queued track from a playing track.
    std::this_thread::sleep_for(450ms);
    XEvent click{};click.xbutton.type=ButtonPress;click.xbutton.display=d;
    click.xbutton.window=playlist;click.xbutton.button=1;
    XWindowAttributes playlist_geometry{};
    XGetWindowAttributes(d,playlist,&playlist_geometry);
    click.xbutton.x=440;click.xbutton.y=playlist_geometry.height-43;click.xbutton.state=0;
    XSendEvent(d,playlist,False,ButtonPressMask,&click);XFlush(d);
    std::this_thread::sleep_for(100ms);
    if(!mode.empty()){
        std::cout<<"PASS: XDND accepted by "<<mode.substr(2)<<'\n';
        XDestroyWindow(d,source);XCloseDisplay(d);return 0;
    }
    // All three floating windows should be in one ICCCM window group.
    Atom leader=XInternAtom(d,"WM_CLIENT_LEADER",False);
    unsigned char* leader_data=nullptr;
    Atom actual=0;int format=0;unsigned long leader_count=0,remaining=0;
    bool grouped=XGetWindowProperty(d,target,leader,0,1,False,XA_WINDOW,
                     &actual,&format,&leader_count,&remaining,&leader_data)==Success &&
                 leader_count==1&&leader_data&&*reinterpret_cast<Window*>(leader_data)==main;
    if(leader_data)XFree(leader_data);
    if(!grouped){std::cerr<<"WM group missing\n";return 8;}
    // Clicking the player should raise player, EQ and playlist as a group.
    XEvent focus_click{};focus_click.xbutton.type=ButtonPress;
    focus_click.xbutton.display=d;focus_click.xbutton.window=main;
    focus_click.xbutton.button=1;focus_click.xbutton.x=8;focus_click.xbutton.y=22;
    XSendEvent(d,main,False,ButtonPressMask,&focus_click);
    XSync(d,False);
    std::this_thread::sleep_for(120ms);
    Window ret,p,*children=nullptr;unsigned int n=0;
    if(!XQueryTree(d,root,&ret,&p,&children,&n))return 9;
    Window foremost=0;
    for(unsigned int i=0;i<n;i++)if(children[i]==target||children[i]==main||
                                          locate(d,children[i],"chinAMP - Equalizer"))foremost=children[i];
    if(children)XFree(children);
    if(foremost!=main){std::cerr<<"Group did not raise player\n";return 10;}
    std::cout<<"PASS: XDND file URI accepted, window leader shared, grouped raise works\n";
    XDestroyWindow(d,source);XCloseDisplay(d);return 0;
}
