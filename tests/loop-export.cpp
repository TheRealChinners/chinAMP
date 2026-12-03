#include <X11/Xlib.h>
#include <string>
#include <thread>
#include <chrono>
#include <iostream>
using namespace std::chrono_literals;
static Window find(Display* d,Window root,const char* name){
    Window r,p,*children=nullptr;unsigned n=0;
    if(!XQueryTree(d,root,&r,&p,&children,&n))return 0;
    Window result=0;
    for(unsigned i=0;i<n;i++){
       char* str=nullptr;
       if(XFetchName(d,children[i],&str)&&str){
          if(std::string(str)==name)result=children[i];
          XFree(str);
       }
    }
    if(children)XFree(children);
    return result;
}
static void click(Display* d,Window w,int x,int y){
    XEvent event{};event.xbutton.type=ButtonPress;event.xbutton.display=d;
    event.xbutton.window=w;event.xbutton.button=1;event.xbutton.x=x;event.xbutton.y=y;
    XSendEvent(d,w,False,ButtonPressMask,&event);XFlush(d);
}
int main(){
    Display* d=XOpenDisplay(nullptr);if(!d)return 1;
    Window playlist=0;
    for(int n=0;n<60;n++){
        playlist=find(d,DefaultRootWindow(d),"chinAMP - Playlist");
        if(playlist)break;std::this_thread::sleep_for(100ms);
    }
    if(!playlist)return 2;
    std::this_thread::sleep_for(200ms);
    click(d,playlist,52,282); // A
    std::this_thread::sleep_for(1450ms);
    click(d,playlist,152,282); // B
    std::this_thread::sleep_for(120ms);
    click(d,playlist,452,282); // WAV export
    XCloseDisplay(d);
    return 0;
}
