// Linux/X11 integration smoke test: user drag, glued movement and undocking.
// Run inside the same X server as the chinAMP process.
#include <X11/Xlib.h>
#include <chrono>
#include <thread>
#include <iostream>
#include <string>
#include <cstdlib>
using namespace std::chrono_literals;
static Window named(Display* d,Window root,const char* name){
    Window rr=0,parent=0,*children=nullptr;unsigned count=0;
    if(!XQueryTree(d,root,&rr,&parent,&children,&count))return 0;
    Window result=0;
    for(unsigned i=0;i<count;i++){
        char* title=nullptr;
        if(XFetchName(d,children[i],&title)&&title){
            XWindowAttributes attrs{};
            if(std::string(title)==name&&XGetWindowAttributes(d,children[i],&attrs)&&
               attrs.map_state==IsViewable)result=children[i];
            XFree(title);
        }
        if(result)break;
    }
    if(children)XFree(children);
    return result;
}
static std::pair<int,int> position(Display* d,Window w){
    int x=0,y=0;Window child=0;
    XTranslateCoordinates(d,w,DefaultRootWindow(d),0,0,&x,&y,&child);
    return {x,y};
}
static void moveto(Display* d,Window w,int x,int y){
    XMoveWindow(d,w,x,y);XSync(d,False);std::this_thread::sleep_for(320ms);
}
static bool expect(Display* d,Window w,int x,int y,const char* what){
    auto [actualx,actualy]=position(d,w);
    bool ok=std::abs(actualx-x)<=2&&std::abs(actualy-y)<=2;
    std::cout<<what<<" "<<actualx<<","<<actualy<<" expected "<<x<<","<<y
             <<(ok?" PASS\n":" FAIL\n");
    return ok;
}
int main(){
    Display* d=XOpenDisplay(nullptr);
    if(!d){std::cerr<<"No DISPLAY\n";return 1;}
    Window root=DefaultRootWindow(d),main=0,eq=0,playlist=0;
    for(int tries=0;tries<60;tries++){
        main=named(d,root,"chinAMP - Player");
        eq=named(d,root,"chinAMP - Equalizer");
        playlist=named(d,root,"chinAMP - Playlist");
        if(main&&eq&&playlist)break;
        std::this_thread::sleep_for(100ms);
    }
    if(!main||!eq||!playlist){std::cerr<<"Missing windows\n";return 2;}
    // Approach the seam with both a gap and a small horizontal offset.
    moveto(d,eq,110,284);
    moveto(d,playlist,102,543);
    auto main_before=position(d,main);
    auto eq_before=position(d,eq);
    auto list_before=position(d,playlist);
    bool aligned=eq_before==std::make_pair(main_before.first,main_before.second+192);
    aligned=aligned&&list_before==std::make_pair(eq_before.first,eq_before.second+259);
    if(!aligned)std::cerr<<"Panels did not align to the adjacent frame edges\n";
    moveto(d,main,170,115);
    auto main_after=position(d,main);
    int dx=main_after.first-main_before.first,dy=main_after.second-main_before.second;
    bool ok=expect(d,eq,eq_before.first+dx,eq_before.second+dy,"EQ follows main")&&aligned;
    ok=expect(d,playlist,list_before.first+dx,list_before.second+dy,"Playlist follows via EQ")&&ok;
    for(int i=0;i<8;i++){
        moveto(d,main,180+i*13,122+i*7);
        auto mm=position(d,main);
        dx=mm.first-main_before.first;dy=mm.second-main_before.second;
        ok=expect(d,eq,eq_before.first+dx,eq_before.second+dy,"No EQ drift")&&ok;
        ok=expect(d,playlist,list_before.first+dx,list_before.second+dy,"No playlist drift")&&ok;
    }
    auto eq_before_detach=position(d,eq),list_before_detach=position(d,playlist);
    moveto(d,eq,eq_before_detach.first+100,eq_before_detach.second+50);
    auto eq_after_detach=position(d,eq);
    int diffx=eq_after_detach.first-eq_before_detach.first;
    int diffy=eq_after_detach.second-eq_before_detach.second;
    ok=expect(d,playlist,list_before_detach.first+diffx,list_before_detach.second+diffy,
              "Playlist follows EQ")&&ok;
    auto list_after_detach=position(d,playlist);
    moveto(d,main,310,200);
    ok=expect(d,eq,eq_after_detach.first,eq_after_detach.second,"EQ stays detached")&&ok;
    ok=expect(d,playlist,list_after_detach.first,list_after_detach.second,"Playlist stays with EQ")&&ok;
    // One-click LINK both snaps panels and attaches them, even if auto
    // edge detection was obstructed by fractional compositor scaling.
    XEvent button{};button.xbutton.type=ButtonPress;button.xbutton.display=d;
    button.xbutton.window=main;button.xbutton.button=1;
    button.xbutton.x=490;button.xbutton.y=13;
    XSendEvent(d,main,False,ButtonPressMask,&button);XFlush(d);
    std::this_thread::sleep_for(420ms);
    Window rootwin;int xx=0,yy=0;unsigned ww=0,hh=0,bb=0,depth=0;
    XGetGeometry(d,main,&rootwin,&xx,&yy,&ww,&hh,&bb,&depth);
    auto main_link=position(d,main);
    auto eq_link=position(d,eq);
    auto pl_link=position(d,playlist);
    ok=expect(d,eq,main_link.first,main_link.second+int(hh+2*bb),"LINK snaps EQ below")&&ok;
    ok=expect(d,playlist,main_link.first+int(ww+2*bb),main_link.second,"LINK snaps PL right")&&ok;
    moveto(d,main,360,210);
    auto moved=position(d,main);
    ok=expect(d,eq,eq_link.first+moved.first-main_link.first,
        eq_link.second+moved.second-main_link.second,"LINK EQ follows")&&ok;
    ok=expect(d,playlist,pl_link.first+moved.first-main_link.first,
        pl_link.second+moved.second-main_link.second,"LINK PL follows")&&ok;
    XCloseDisplay(d);
    return ok?0:3;
}
