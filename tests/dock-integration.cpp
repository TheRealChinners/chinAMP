// Run inside the same disposable X11 display as the player.
#include <X11/Xlib.h>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

using namespace std::chrono_literals;

static bool viewable(Display* d,Window window){
    XWindowAttributes attrs{};
    return XGetWindowAttributes(d,window,&attrs)&&attrs.map_state==IsViewable;
}

static Window named(Display* d,Window root,const char* name){
    Window rr=0,parent=0,*children=nullptr;
    unsigned count=0;
    if(!XQueryTree(d,root,&rr,&parent,&children,&count))return 0;
    Window result=0;
    for(unsigned i=0;i<count&&!result;++i){
        char* title=nullptr;
        if(XFetchName(d,children[i],&title)&&title){
            if(std::string(title)==name&&viewable(d,children[i]))result=children[i];
            XFree(title);
        }
    }
    if(children)XFree(children);
    return result;
}

template<class Predicate>
static bool wait_for(Predicate done){
    const auto deadline=std::chrono::steady_clock::now()+6s;
    do {
        if(done())return true;
        std::this_thread::sleep_for(10ms);
    } while(std::chrono::steady_clock::now()<deadline);
    return false;
}

static std::pair<int,int> position(Display* d,Window w){
    int x=0,y=0;
    Window child=0;
    XTranslateCoordinates(d,w,DefaultRootWindow(d),0,0,&x,&y,&child);
    return {x,y};
}

static void move(Display* d,Window w,int x,int y){
    XMoveWindow(d,w,x,y);
    XSync(d,False);
}

static void click(Display* d,Window w,int x,int y){
    XEvent event{};
    event.xbutton.type=ButtonPress;
    event.xbutton.display=d;
    event.xbutton.window=w;
    event.xbutton.button=1;
    event.xbutton.x=x;
    event.xbutton.y=y;
    XSendEvent(d,w,False,ButtonPressMask,&event);
    XFlush(d);
}

static bool check(bool ok,const char* description){
    std::cout<<description<<(ok?" PASS\n":" FAIL\n");
    return ok;
}

static XErrorHandler default_error;
static int handle_x_error(Display* d,XErrorEvent* event){
    // SDL may destroy its temporary window between the tree and name queries.
    if(event->error_code==BadWindow)return 0;
    return default_error(d,event);
}

int main(){
    Display* d=XOpenDisplay(nullptr);
    if(!d)return 1;
    default_error=XSetErrorHandler(handle_x_error);
    const Window root=DefaultRootWindow(d);
    Window main=0,eq=0,playlist=0;
    if(!wait_for([&]{
        main=named(d,root,"chinAMP - Player");
        eq=named(d,root,"chinAMP - Equalizer");
        playlist=named(d,root,"chinAMP - Playlist");
        return main&&eq&&playlist;
    }))return 2;

    move(d,eq,118,279);
    Window dock_eq=0;
    if(!check(wait_for([&]{return (dock_eq=named(d,main,"chinAMP - Equalizer"));}),
              "EQ attaches as a child of the player"))return 3;

    // Give the playlist time to settle in the EQ slot. It must stay floating.
    move(d,playlist,120,276);
    std::this_thread::sleep_for(320ms);
    bool ok=check(viewable(d,playlist)&&!named(d,main,"chinAMP - Playlist"),
                  "Playlist cannot attach below the player");
    move(d,playlist,648,85);
    Window dock_list=0;
    if(!check(wait_for([&]{return (dock_list=named(d,main,"chinAMP - Playlist"));}),
              "Playlist attaches on the right"))return 4;

    auto follows_exactly=[&]{
        auto [x,y]=position(d,main);
        return position(d,dock_eq)==std::make_pair(x,y+190) &&
               position(d,dock_list)==std::make_pair(x+520,y);
    };
    // XSync confirms each parent move before the next step. No time is
    // allowed for the app to catch up by issuing separate panel moves.
    bool locked=follows_exactly();
    for(int i=0;i<40&&locked;++i){
        move(d,main,135+i*3,91+i);
        locked=follows_exactly();
    }
    ok=check(locked,"Both docked panels move with their parent at every step")&&ok;

    click(d,dock_eq,488,12);
    ok=check(wait_for([&]{return viewable(d,eq)&&!viewable(d,dock_eq)&&viewable(d,dock_list);}),
             "Float detaches just the EQ")&&ok;
    click(d,main,488,12);
    ok=check(wait_for([&]{return viewable(d,dock_eq)&&viewable(d,dock_list);}),
             "LINK attaches both panels")&&ok;

    click(d,main,360,135);
    ok=check(wait_for([&]{return !viewable(d,dock_eq)&&viewable(d,dock_list);}),
             "EQ toggle hides the embedded panel")&&ok;
    click(d,main,360,135);
    ok=check(wait_for([&]{return viewable(d,dock_eq)&&follows_exactly();}),
             "EQ toggle restores the same dock position")&&ok;

    XResizeWindow(d,main,1100,470);
    XSync(d,False);
    ok=check(wait_for([&]{
        auto [x,y]=position(d,main);
        return position(d,dock_eq)==std::make_pair(x,y+213) &&
               position(d,dock_list)==std::make_pair(x+580,y);
    }),"Resizing the parent keeps the dock seams aligned")&&ok;

    click(d,main,548,12);
    ok=check(wait_for([&]{return viewable(d,eq)&&viewable(d,playlist)&&
                                !viewable(d,dock_eq)&&!viewable(d,dock_list);}),
             "FREE restores both floating windows")&&ok;
    auto [x,y]=position(d,main);
    move(d,eq,x,y+214);
    ok=check(wait_for([&]{return viewable(d,dock_eq);}),"EQ reattaches below the player")&&ok;
    move(d,playlist,x,y+472);
    ok=check(wait_for([&]{
        return viewable(d,dock_list)&&position(d,dock_list)==std::make_pair(x,y+470);
    }),"Playlist stacks below the EQ in its own slot")&&ok;
    click(d,main,548,12);
    if(!wait_for([&]{return viewable(d,eq)&&viewable(d,playlist);}))return 6;
    move(d,eq,840,100);
    move(d,playlist,x,y+214);
    ok=check(wait_for([&]{
        return viewable(d,dock_list)&&position(d,dock_list)==std::make_pair(x,y+213);
    }),"Playlist docks directly below the player while the EQ is floating")&&ok;
    move(d,main,x+18,y+7);
    std::tie(x,y)=position(d,main);
    ok=check(position(d,dock_list)==std::make_pair(x,y+213),
             "Playlist stays attached without the EQ")&&ok;
    move(d,eq,x,y+574);
    ok=check(wait_for([&]{
        return viewable(d,dock_eq)&&position(d,dock_list)==std::make_pair(x,y+470);
    }),"Adding the EQ moves the playlist into the next slot")&&ok;

    click(d,main,548,12);
    if(!wait_for([&]{return viewable(d,eq)&&viewable(d,playlist);}))return 7;
    move(d,eq,820,72);
    move(d,playlist,820,333);
    ok=check(wait_for([&]{return named(d,eq,"chinAMP - Playlist")==dock_list;}),
             "Playlist docks under a floating EQ")&&ok;
    move(d,eq,790,90);
    auto eq_origin=position(d,eq);
    ok=check(position(d,dock_list)==std::make_pair(eq_origin.first,eq_origin.second+257),
             "Playlist moves with the floating EQ")&&ok;
    move(d,eq,x,y+214);
    ok=check(wait_for([&]{
        return viewable(d,dock_eq)&&named(d,main,"chinAMP - Playlist")==dock_list&&
               position(d,dock_list)==std::make_pair(x,y+470);
    }),"The EQ and its playlist join the player together")&&ok;
    XCloseDisplay(d);
    return ok?0:5;
}
