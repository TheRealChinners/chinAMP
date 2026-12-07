#include <X11/Xlib.h>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <utility>

using namespace std::chrono_literals;

static Window find_visible(Display* display,Window parent,const std::string& name){
    Window root=0,owner=0,*children=nullptr;
    unsigned count=0;
    if(!XQueryTree(display,parent,&root,&owner,&children,&count))return 0;
    Window found=0;
    for(unsigned i=0;i<count&&!found;++i){
        char* title=nullptr;
        XWindowAttributes attrs{};
        if(XFetchName(display,children[i],&title)&&title){
            if(name==title&&XGetWindowAttributes(display,children[i],&attrs)&&
               attrs.map_state==IsViewable)found=children[i];
            XFree(title);
        }
    }
    if(children)XFree(children);
    return found;
}
static int ignore_closed_window(Display*,XErrorEvent* event){
    return event->error_code==BadWindow?0:1;
}
static std::pair<int,int> origin(Display* display,Window window){
    int x=0,y=0;
    Window child=0;
    XTranslateCoordinates(display,window,DefaultRootWindow(display),0,0,&x,&y,&child);
    return {x,y};
}
static void click(Display* display,Window window,int x,int y){
    XEvent event{};
    event.xbutton.type=ButtonPress;
    event.xbutton.display=display;
    event.xbutton.window=window;
    event.xbutton.button=Button1;
    event.xbutton.x=x;
    event.xbutton.y=y;
    XSendEvent(display,window,False,ButtonPressMask,&event);
    XFlush(display);
}

int main(){
    Display* display=XOpenDisplay(nullptr);
    if(!display)return 1;
    XSetErrorHandler(ignore_closed_window);
    const Window root=DefaultRootWindow(display);
    Window player=0,equalizer=0,playlist=0,scopes=0;
    for(int attempt=0;attempt<100;++attempt){
        player=find_visible(display,root,"chinAMP - Player");
        equalizer=player?find_visible(display,player,"chinAMP - Equalizer"):0;
        playlist=player?find_visible(display,player,"chinAMP - Playlist"):0;
        scopes=player?find_visible(display,player,"chinAMP - Channel scopes"):0;
        if(player&&equalizer&&playlist&&scopes)break;
        std::this_thread::sleep_for(100ms);
    }
    if(!player||!equalizer||!playlist||!scopes){
        std::cerr<<"Saved dock layout did not return\n";
        return 2;
    }
    const auto [x,y]=origin(display,player);
    if(x!=65||y!=81||origin(display,scopes)!=std::make_pair(x,y+190)||
       origin(display,equalizer)!=std::make_pair(x,y+447)||
       origin(display,playlist)!=std::make_pair(x,y+704)){
        std::cerr<<"Saved panel positions did not return\n";
        return 3;
    }
    XWindowAttributes playlist_size{};
    XGetWindowAttributes(display,playlist,&playlist_size);
    click(display,playlist,playlist_size.width-75,playlist_size.height-107); // Enable the track gap.
    click(display,player,135,170); // Resume the saved track.
    std::this_thread::sleep_for(900ms);
    click(display,player,220,170); // Pause.
    click(display,player,350,12);  // Switch from 192 kHz to 48 kHz while paused.
    click(display,player,350,12);  // Advance from 48 kHz to 96 kHz.
    std::this_thread::sleep_for(800ms);

    XEvent quit{};
    quit.xclient.type=ClientMessage;
    quit.xclient.display=display;
    quit.xclient.window=player;
    quit.xclient.message_type=XInternAtom(display,"WM_PROTOCOLS",False);
    quit.xclient.format=32;
    quit.xclient.data.l[0]=long(XInternAtom(display,"WM_DELETE_WINDOW",False));
    XSendEvent(display,player,False,NoEventMask,&quit);
    XSync(display,False);
    XCloseDisplay(display);
}
