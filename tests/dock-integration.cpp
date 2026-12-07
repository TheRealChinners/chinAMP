// Run inside the same disposable X11 display as the player.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <vector>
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

static void drag_bottom(Display* d,Window window,int height,int delta){
    const auto [x,y]=position(d,window);
    XEvent event{};
    event.xbutton.type=ButtonPress;
    event.xbutton.display=d;
    event.xbutton.window=window;
    event.xbutton.button=Button1;
    event.xbutton.x=240;
    event.xbutton.y=height-4;
    event.xbutton.x_root=x+event.xbutton.x;
    event.xbutton.y_root=y+event.xbutton.y;
    XSendEvent(d,window,False,ButtonPressMask,&event);

    XEvent motion{};
    motion.xmotion.type=MotionNotify;
    motion.xmotion.display=d;
    motion.xmotion.window=window;
    motion.xmotion.y_root=event.xbutton.y_root+delta;
    XSendEvent(d,window,False,PointerMotionMask,&motion);
    event.xbutton.type=ButtonRelease;
    event.xbutton.y_root+=delta;
    XSendEvent(d,window,False,ButtonReleaseMask,&event);
    XFlush(d);
}

static std::pair<int,int> size(Display* d,Window window){
    XWindowAttributes attrs{};
    XGetWindowAttributes(d,window,&attrs);
    return {attrs.width,attrs.height};
}

static void key(Display* d,Window window,KeySym symbol){
    XEvent event{};
    event.xkey.type=KeyPress;
    event.xkey.display=d;
    event.xkey.window=window;
    event.xkey.keycode=XKeysymToKeycode(d,symbol);
    XSendEvent(d,window,False,KeyPressMask,&event);
    XFlush(d);
}

static std::vector<unsigned long> visualizer(Display* d,Window player){
    auto* image=XGetImage(d,player,16,69,130,54,AllPlanes,ZPixmap);
    if(!image)return {};
    std::vector<unsigned long> pixels;
    for(int y=0;y<image->height;++y)
        for(int x=0;x<image->width;++x)pixels.push_back(XGetPixel(image,x,y));
    XDestroyImage(image);
    return pixels;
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

    XResizeWindow(d,main,1100,413);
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
    move(d,playlist,x,y+415);
    ok=check(wait_for([&]{
        return viewable(d,dock_list)&&position(d,dock_list)==std::make_pair(x,y+413);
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
        return viewable(d,dock_eq)&&position(d,dock_list)==std::make_pair(x,y+413);
    }),"Adding the EQ moves the playlist into the next slot")&&ok;

    click(d,main,548,12);
    if(!wait_for([&]{return viewable(d,eq)&&viewable(d,playlist);}))return 7;
    move(d,eq,820,72);
    move(d,playlist,820,276);
    ok=check(wait_for([&]{return named(d,eq,"chinAMP - Playlist")==dock_list;}),
             "Playlist docks under a floating EQ")&&ok;
    move(d,eq,790,90);
    auto eq_origin=position(d,eq);
    ok=check(position(d,dock_list)==std::make_pair(eq_origin.first,eq_origin.second+200),
             "Playlist moves with the floating EQ")&&ok;
    move(d,eq,x,y+214);
    ok=check(wait_for([&]{
        return viewable(d,dock_eq)&&named(d,main,"chinAMP - Playlist")==dock_list&&
               position(d,dock_list)==std::make_pair(x,y+413);
    }),"The EQ and its playlist join the player together")&&ok;
    // Use the Info view so its pixels are stable with playback stopped.
    const auto spectrum=visualizer(d,main);
    key(d,main,XK_i);
    if(!check(wait_for([&]{return visualizer(d,main)!=spectrum;}),
              "The player switches independently to Info"))return 8;
    const auto info=visualizer(d,main);
    click(d,main,318,134);
    Window scopes=0,dock_scopes=0;
    if(!check(wait_for([&]{return (scopes=named(d,root,"chinAMP - Channel scopes"));}),
              "Scopes button opens the floating panel"))return 9;
    const auto eq_size=size(d,dock_eq);
    ok=check(size(d,scopes)==std::make_pair(520,200)&&eq_size==std::make_pair(580,200)&&visualizer(d,main)==info,
             "Floating scopes start at the default panel size and preserve Info")&&ok;
    XResizeWindow(d,scopes,500,185);
    XSync(d,False);
    ok=check(wait_for([&]{return size(d,scopes)==std::make_pair(500,185);})&&size(d,dock_eq)==eq_size,
             "Floating scopes can be resized independently of the EQ")&&ok;
    move(d,scopes,x,y+415);
    if(!check(wait_for([&]{return (dock_scopes=named(d,main,"chinAMP - Channel scopes"));}),
              "Dropping Scopes below the EQ docks it above the EQ"))return 10;
    auto has_scope_stack=[&]{
        const auto [px,py]=position(d,main);
        return size(d,dock_scopes)==std::make_pair(eq_size.first,185)&&
               position(d,dock_scopes)==std::make_pair(px,py+213)&&
               position(d,dock_eq)==std::make_pair(px,py+398)&&
               position(d,dock_list)==std::make_pair(px,py+598);
    };
    ok=check(wait_for(has_scope_stack),"Scopes, EQ and playlist stack without overlap")&&ok;
    move(d,main,x+20,y+12);
    ok=check(has_scope_stack(),"Scopes move with the same native player window")&&ok;
    key(d,main,XK_c);
    ok=check(wait_for([&]{
        const auto [px,py]=position(d,main);
        return !viewable(d,dock_scopes)&&position(d,dock_eq)==std::make_pair(px,py+213);
    }),"Hiding scopes closes the slot")&&ok;
    key(d,main,XK_c);
    ok=check(wait_for([&]{return viewable(d,dock_scopes)&&has_scope_stack();}),
             "Showing scopes restores its slot")&&ok;
    ok=check(wait_for([&]{return visualizer(d,main)==info;}),
             "Toggling scopes keeps Info selected")&&ok;
    click(d,dock_scopes,548,12);
    ok=check(wait_for([&]{return viewable(d,scopes)&&!viewable(d,dock_scopes)&&viewable(d,dock_eq)&&
                                size(d,scopes)==std::make_pair(500,185);}),
             "Float restores the scopes' independent size")&&ok;
    click(d,main,548,12);
    ok=check(wait_for([&]{return viewable(d,dock_scopes)&&has_scope_stack();}),
             "Link also docks the scopes")&&ok;
    drag_bottom(d,dock_scopes,185,-100);
    ok=check(wait_for([&]{
        const auto [px,py]=position(d,main);
        return size(d,dock_scopes).second==140&&position(d,dock_eq)==std::make_pair(px,py+353);
    }),"Docked scopes shrink with the bottom grip")&&ok;
    drag_bottom(d,dock_eq,200,-100);
    ok=check(wait_for([&]{
        const auto [px,py]=position(d,main);
        return size(d,dock_eq).second==172&&position(d,dock_list)==std::make_pair(px,py+525);
    }),"Docked EQ shrinks with the bottom grip")&&ok;
    click(d,main,548,12);
    ok=check(wait_for([&]{return viewable(d,scopes)&&viewable(d,eq)&&viewable(d,playlist)&&
                                size(d,scopes)==std::make_pair(500,140)&&size(d,eq).second==172;}),
             "Free preserves the compact scope and EQ heights")&&ok;
    XCloseDisplay(d);
    return ok?0:5;
}
