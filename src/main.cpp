// chinAMP: independent Linux audio player (MIT). No Winamp source included.
// X11 GUI + SDL2 audio callback + native biquad EQ + 1024-point FFT, spectrogram and VU meters.
#define _POSIX_C_SOURCE 200809L
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iomanip>
#include <locale>
#include <iterator>
#include <cassert>
#include <mutex>
#include <numeric>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <spawn.h>
#include <sys/stat.h>
#include <linux/fs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <dlfcn.h>
#include <cstdint>
#include <limits>
#include <tuple>
#include <utility>
#include <unordered_set>
#include <deque>
#include "local_network.hpp"
#include "tracker_info.hpp"

namespace fs = std::filesystem;
using namespace std::chrono_literals;
constexpr int STANDARD_RATE=48000, MID_RATE=96000, HIGH_RATE=192000, FFT_N=1024;
constexpr double PI=3.14159265358979323846;
constexpr std::array<double,10> FREQ={60,170,310,600,1000,3000,6000,12000,14000,16000};
static std::string trim(std::string s) {
    const auto first=s.find_first_not_of(" \r\n\t");
    if(first==std::string::npos) return {};
    const auto last=s.find_last_not_of(" \r\n\t");
    return s.substr(first,last-first+1);
}
static std::string lower(std::string s) {
    for(char &c:s) if(c>='A'&&c<='Z') c=char(c+32);
    return s;
}
static constexpr std::array audio_extensions={
    ".mp3",".flac",".ogg",".opus",".wav",".aiff",".aif",".m4a",".aac",".wma",".mp4",".ape",".wv"
};
static constexpr std::array module_extensions={
    ".mod",".xm",".s3m",".it",".mptm",".669",".amf",".ams",".dbm",".digi",".dmf",".dsm",
    ".dtm",".far",".gdm",".ice",".imf",".j2b",".m15",".mdl",".med",".mmcmp",".mms",".mo3",
    ".mt2",".mtm",".nst",".okt",".plm",".ppm",".psm",".pt36",".ptm",".sfx",".sfx2",
    ".st26",".stk",".stm",".stp",".ult",".umx",".wow",".xpk"
};
static bool module_file(const fs::path& path){
    const auto extension=lower(path.extension().string());
    return std::find(module_extensions.begin(),module_extensions.end(),extension)!=module_extensions.end();
}
static bool audio_file(const fs::path& path){
    const auto extension=lower(path.extension().string());
    return std::find(audio_extensions.begin(),audio_extensions.end(),extension)!=audio_extensions.end()||
        module_file(path);
}
static std::string picker_filter(){
    std::string filter="Audio, tracker modules and playlists (";
    for(const auto* extension:audio_extensions)filter+="*"+std::string(extension)+" ";
    for(const auto* extension:module_extensions)filter+="*"+std::string(extension)+" ";
    return filter+"*.m3u *.m3u8)";
}
static std::string home_cfg() {
    const char* xdg=std::getenv("XDG_CONFIG_HOME");
    if(xdg&&*xdg) return std::string(xdg)+"/chinamp";
    const char* h=std::getenv("HOME");
    return std::string(h&&*h?h:".")+"/.config/chinamp";
}
static std::string basename(const std::string& f) {
    return fs::path(f).filename().string();
}
static std::string find_executable(const std::string& command) {
    const char* path=std::getenv("PATH");
    if(!path)return {};
    std::stringstream entries(path);
    std::string directory;
    while(std::getline(entries,directory,':')){
        if(directory.empty()||directory.front()!='/')continue;
        std::string candidate=directory+"/"+command;
        if(access(candidate.c_str(),X_OK)==0)return candidate;
    }
    return {};
}

class LocalMedia {
    int fd=-1;
public:
    explicit LocalMedia(const std::string& path){
        if(path.find('\0')!=std::string::npos)return;
        fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOCTTY);
        struct stat info{};
        if(fd>=0&&(fstat(fd,&info)!=0||!S_ISREG(info.st_mode))){
            close(fd);
            fd=-1;
        }
    }
    LocalMedia(const LocalMedia&)=delete;
    LocalMedia& operator=(const LocalMedia&)=delete;
    ~LocalMedia(){if(fd>=0)close(fd);}
    int get() const{return fd;}
};
class TemporaryFile {
    std::string path;
    int fd;
public:
    explicit TemporaryFile(std::string pattern):path(std::move(pattern)),fd(mkostemp(path.data(),O_CLOEXEC)){}
    TemporaryFile(const TemporaryFile&)=delete;
    TemporaryFile& operator=(const TemporaryFile&)=delete;
    ~TemporaryFile(){
        if(fd<0)return;
        close(fd);
        unlink(path.c_str());
    }
    int get() const{return fd;}
    const std::string& name() const{return path;}
    bool publish_new(const fs::path& destination) const{
        if(syscall(SYS_renameat2,AT_FDCWD,path.c_str(),AT_FDCWD,destination.c_str(),
                   RENAME_NOREPLACE)==0)return true;
        if(errno!=ENOSYS&&errno!=EINVAL&&errno!=EOPNOTSUPP)return false;
        return link(path.c_str(),destination.c_str())==0;
    }
};
static bool write_all(int fd,const std::string& text){
    size_t offset=0;
    while(offset<text.size()){
        const auto written=write(fd,text.data()+offset,text.size()-offset);
        if(written<0&&errno==EINTR)continue;
        if(written<=0)return false;
        offset+=size_t(written);
    }
    return true;
}
static bool valid_input_path(const std::string& path){
    return !path.empty()&&path.size()<=4096&&path.find_first_of("\r\n")==std::string::npos&&
           path.find('\0')==std::string::npos;
}
static constexpr const char* local_media_path="/proc/self/fd/0";
static constexpr const char* audio_formats="aac,aiff,ape,asf,flac,mov,mp4,m4a,3gp,3g2,mj2,mp3,ogg,wav,wv";

static void append_media_input(std::vector<std::string>& command,const std::string& path,
                               bool ffprobe=false,int rate=0){
    const bool tracker=module_file(path);
    command.insert(command.end(),{"-protocol_whitelist","file,pipe","-format_whitelist",
                                  tracker?"libopenmpt":audio_formats});
    if(tracker){
        command.insert(command.end(),{"-f","libopenmpt"});
        if(rate)command.insert(command.end(),{"-sample_rate",std::to_string(rate)});
    }
    if(!ffprobe)command.push_back("-i");
    command.push_back(local_media_path);
}

static pid_t spawn(const std::vector<std::string>& cmd,int input,int output) {
    // The metadata worker re-execs chinAMP. Media paths never select executables.
    const auto executable=cmd.front()=="/proc/self/exe"?cmd.front():find_executable(cmd.front());
    if(executable.empty())return -1;
    std::vector<char*> args;
    for(const auto& part:cmd)args.push_back(const_cast<char*>(part.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    if(posix_spawn_file_actions_init(&actions)!=0)return -1;
    int error=0;
    if(input>=0)error=posix_spawn_file_actions_adddup2(&actions,input,STDIN_FILENO);
    if(!error&&output>=0)error=posix_spawn_file_actions_adddup2(&actions,output,STDOUT_FILENO);
    if(!error)error=posix_spawn_file_actions_addclosefrom_np(&actions,3);
    pid_t child=-1;
    posix_spawnattr_t attributes;
    if(!error){
        error=posix_spawnattr_init(&attributes);
        if(!error){
            error=posix_spawnattr_setflags(&attributes,POSIX_SPAWN_SETPGROUP);
            if(!error)error=posix_spawnattr_setpgroup(&attributes,0);
            if(!error)error=posix_spawn(&child,executable.c_str(),&actions,&attributes,args.data(),environ);
            posix_spawnattr_destroy(&attributes);
        }
    }
    posix_spawn_file_actions_destroy(&actions);
    return error?-1:child;
}

using Clock=std::chrono::steady_clock;
static bool cancelled(const std::atomic<bool>* cancel){return cancel&&cancel->load();}
static bool finish_child(pid_t child,Clock::time_point deadline,const std::atomic<bool>* cancel){
    int status=0;
    while(!cancelled(cancel)&&Clock::now()<deadline){
        const pid_t done=waitpid(child,&status,WNOHANG);
        if(done==child)return WIFEXITED(status)&&WEXITSTATUS(status)==0;
        if(done<0&&errno!=EINTR)return false;
        std::this_thread::sleep_for(5ms);
    }
    // The unreaped leader still owns its process ID, even if it has exited.
    kill(-child,SIGKILL);
    while(waitpid(child,&status,0)<0&&errno==EINTR){}
    return false;
}
static std::string capture(const std::vector<std::string>& cmd,int input=-1,
                           std::chrono::milliseconds timeout=10s,
                           const std::atomic<bool>* cancel=nullptr) {
    int pipes[2];
    if(pipe2(pipes,O_CLOEXEC)!=0)return {};
    const pid_t child=spawn(cmd,input,pipes[1]);
    close(pipes[1]);
    if(child<0){close(pipes[0]);return {};}
    const auto deadline=timeout.count()?Clock::now()+timeout:Clock::time_point::max();
    std::string result;
    bool complete=false;
    pollfd output{pipes[0],POLLIN,0};
    while(!cancelled(cancel)&&Clock::now()<deadline){
        const int ready=poll(&output,1,40);
        if(ready<0&&errno!=EINTR)break;
        if(ready<=0)continue;
        char chunk[8192];
        const ssize_t n=read(pipes[0],chunk,sizeof(chunk));
        if(n<0&&errno==EINTR)continue;
        if(n==0){complete=true;break;}
        if(n<0||result.size()+size_t(n)>1024*1024)break;
        result.append(chunk,size_t(n));
    }
    close(pipes[0]);
    const bool ok=finish_child(child,complete?deadline:Clock::now(),cancel);
    return complete&&ok?result:std::string{};
}
// Read a second, source-channel PCM stream only when the scopes are visible.
class ScopeStream {
    static constexpr int max_audio_channels=64;
    int pipe_fd=-1,channels=0,visible_channels=0;
    std::optional<int> tracker_note_channels;
    pid_t child=-1;
    size_t frames=0,carry=0;
    double start_position=0.;
    bool tracker_worker=false;
    Clock::time_point last_data{};
    std::array<unsigned char,32768+max_audio_channels*sizeof(float)> bytes{};

    void close_stream() {
        if(pipe_fd>=0)close(pipe_fd);
        // Give the tracker helper time to reap its channel renderers after EOF.
        if(child>=0)finish_child(child,Clock::now()+(tracker_worker?60ms:0ms),nullptr);
        pipe_fd=-1;
        child=-1;
    }
    static bool would_retry(){return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;}
public:
    static constexpr size_t points=128;
    std::array<std::array<float,points>,max_scope_channels> samples{};
    bool failed=false,finished=false;
    ~ScopeStream(){stop();}
    void stop() {
        close_stream();
        tracker_note_channels.reset();
        frames=carry=0;
        samples={};
        failed=finished=false;
    }
    void start(const std::string& file,int total,double position) {
        stop();
        const bool tracker=module_file(file);
        const LocalMedia input(file);
        if(input.get()<0||total<=0||
           total>(tracker?max_tracker_channels:max_audio_channels)||
           !std::isfinite(position)||position<0){
            failed=true;
            return;
        }
        int fds[2];
        if(pipe2(fds,O_CLOEXEC)!=0){failed=true;return;}
        if(fcntl(fds[0],F_SETFL,O_NONBLOCK)<0){
            close(fds[0]);close(fds[1]);failed=true;return;
        }
        std::ostringstream time;
        time.imbue(std::locale::classic());
        time<<std::fixed<<std::setprecision(6)<<position;
        visible_channels=std::min(total,max_scope_channels);
        std::vector<std::string> command;
        if(tracker){
            command={"/proc/self/exe","--module-scopes",std::to_string(visible_channels),time.str()};
        } else {
            command={"ffmpeg","-hide_banner","-loglevel","error","-nostdin","-ss",time.str()};
            append_media_input(command,file);
            command.insert(command.end(),{"-map","0:a:0","-vn","-sn","-dn","-ar",
                std::to_string(scope_sample_rate),"-f","f32le","-acodec","pcm_f32le","pipe:1"});
        }
        child=spawn(command,input.get(),fds[1]);
        close(fds[1]);
        if(child<0){close(fds[0]);failed=true;return;}
        channels=tracker?visible_channels:total;
        tracker_worker=tracker;
        start_position=position;
        pipe_fd=fds[0];
        last_data=Clock::now();
    }
    bool started() const{return child>=0||failed||finished;}
    size_t write_position() const{return frames%points;}
    bool has_samples() const{return frames>0;}
    std::optional<int> note_channels() const{return tracker_note_channels;}
    void advance(double position,bool paused=false) {
        if(pipe_fd<0||!std::isfinite(position))return;
        if(paused)last_data=Clock::now();
        if(tracker_worker&&!tracker_note_channels){
            uint8_t count=0;
            const ssize_t got=read(pipe_fd,&count,sizeof count);
            if(got<0&&would_retry()&&Clock::now()-last_data<=5s)return;
            if(got!=ssize_t(sizeof count)||count>max_tracker_channels){
                close_stream();
                failed=true;
                return;
            }
            tracker_note_channels=count;
            visible_channels=channels=std::min(visible_channels,int(count));
            last_data=Clock::now();
            if(!channels){
                close_stream();
                finished=true;
                return;
            }
        }
        if(paused)return;
        const auto target=std::max(points,size_t(std::clamp(position-start_position,0.,1.e8)*scope_sample_rate));
        if(frames>=target)return;
        const size_t stride=size_t(channels)*sizeof(float);
        size_t budget=4*32768;
        while(frames<target&&budget>0){
            const size_t wanted=std::min({size_t(32768),budget,(target-frames)*stride-carry});
            const ssize_t got=read(pipe_fd,bytes.data()+carry,wanted);
            if(got==0||(got<0&&!would_retry())){
                close_stream();
                // A finished stream remains latched until the next track or reopening the window.
                finished=true;
                if(!frames)failed=true;
                return;
            }
            if(got<0)break;
            last_data=Clock::now();
            budget-=size_t(got);
            const size_t have=carry+size_t(got),count=have/stride;
            for(size_t i=count>points?count-points:0;i<count;++i){
                const size_t dst=(frames+i)%points;
                for(int ch=0;ch<visible_channels;++ch){
                    float pcm;
                    const size_t offset=i*stride+size_t(ch)*sizeof(pcm);
                    std::memcpy(&pcm,bytes.data()+offset,sizeof pcm);
                    samples[size_t(ch)][dst]=std::isfinite(pcm)?std::clamp(pcm,-1.f,1.f):0.f;
                }
            }
            frames+=count;
            carry=have%stride;
            if(carry)std::memmove(bytes.data(),bytes.data()+count*stride,carry);
        }
        if(Clock::now()-last_data>5s){
            stop();
            failed=true;
        }
    }
};

// Inexpensive loop-end suggestion: compare short waveform segments at A
// and potential B boundaries. This is similarity search, NOT a BPM detector.
static double find_matching_loop_end(const std::string& path,double start,double duration,
                                     const std::atomic<bool>* cancel=nullptr){
    if(duration-start<2.3)return -1;
    double length=std::min(18.,duration-start);
    std::ostringstream pos,take;pos<<std::fixed<<std::setprecision(4)<<start;
    take<<std::fixed<<std::setprecision(4)<<length;
    const LocalMedia input(path);
    if(input.get()<0)return -1;
    std::vector<std::string> command={"ffmpeg","-hide_banner","-loglevel","error","-nostdin","-ss",pos.str()};
    append_media_input(command,path);
    command.insert(command.end(),{"-vn","-sn","-dn","-t",take.str(),
                                  "-f","f32le","-ar","8000","-ac","1","pipe:1"});
    auto audio=capture(command,input.get(),10s,cancel);
    constexpr int SR=8000,N=512;
    size_t count=audio.size()/sizeof(float);
    if(count<size_t(2*SR+N))return -1;
    std::vector<float> samples(count);
    std::memcpy(samples.data(),audio.data(),count*sizeof(float));
    for(auto& sample:samples)
        sample=std::isfinite(sample)?std::clamp(sample,-32.f,32.f):0.f;
    double energy_a=0.;for(int i=0;i<N;i++)energy_a+=samples[size_t(i)]*samples[size_t(i)];
    if(energy_a<0.000001)return -1;
    double winner=-1e10;size_t best=0;
    const size_t last=std::min(count-size_t(N),size_t(16*SR));
    for(size_t index=2*SR;index<=last;index+=80){
        double dot=0.,energy_b=0.;
        for(int i=0;i<N;i++){
            float sample=samples[index+size_t(i)];
            dot+=samples[size_t(i)]*sample;energy_b+=sample*sample;
        }
        if(energy_b<0.000001)continue;
        double similarity=dot/std::sqrt(energy_a*energy_b);
        // A quiet sample join also helps prevent a sharp discontinuity.
        double boundary=std::abs(samples[index]-samples[0]);
        double score=similarity-.12*boundary;
        if(score>winner){winner=score;best=index;}
    }
    if(best==0 || winner<.15)return -1;
    return start+double(best)/SR;
}
static bool exists_cmd(const char* cmd){return !find_executable(cmd).empty();}
// RFC 8089 local file URI subset used by Dolphin/XDND. Remote URIs are rejected.
static std::optional<std::string> drop_path(std::string uri) {
    if(!valid_input_path(uri))return std::nullopt;
    uri=trim(uri);
    if(uri.rfind("file:",0)==0) {
        uri.erase(0,5);
        if(uri.rfind("//",0)==0) {
            uri.erase(0,2);
            auto slash=uri.find('/');
            if(slash==std::string::npos)return std::nullopt;
            std::string host=lower(uri.substr(0,slash));
            if(!host.empty()&&host!="localhost")return std::nullopt;
            uri.erase(0,slash);
        }
        std::string decoded;
        for(size_t i=0;i<uri.size();i++) {
            if(uri[i]=='%') {
                if(i+2>=uri.size())return std::nullopt;
                auto hex=[](char c)->int{
                    if(c>='0'&&c<='9')return c-'0';
                    if(c>='a'&&c<='f')return c-'a'+10;
                    if(c>='A'&&c<='F')return c-'A'+10;
                    return -1;
                };
                int a=hex(uri[i+1]),b=hex(uri[i+2]);
                if(a<0||b<0)return std::nullopt;
                char next=char(a*16+b);
                if(next=='\0')return std::nullopt;
                decoded+=next;i+=2;
            } else decoded+=uri[i];
        }
        uri=std::move(decoded);
    }
    if(!valid_input_path(uri)||uri[0]!='/')return std::nullopt;
    return uri;
}
// Keep one blank line between text blocks. Embedded tags are data, not UI markup.
static std::string normalize_info(const std::string& raw){
    constexpr size_t max_bytes=32768;
    std::string result,line;
    bool blank=false;
    size_t lines=0;
    auto append_line=[&]{
        auto content=trim(std::move(line));
        line.clear();
        if(content.empty()){blank=!result.empty();return;}
        if(blank)result+='\n';
        result+=content+'\n';
        blank=false;
        ++lines;
    };
    for(size_t i=0;i<raw.size()&&i<max_bytes&&lines<384;++i){
        const unsigned char c=raw[i];
        if(c=='\n'||c=='\r'){
            append_line();
            if(c=='\r'&&i+1<raw.size()&&raw[i+1]=='\n')++i;
        } else if(c=='\t')line+=' ';
        else if(c>=32&&c!=127)line+=char(c);
    }
    if(!line.empty()&&lines<384)append_line();
    if(!result.empty())result.pop_back();
    return result;
}

struct AudioMetadata {
    std::string caption="Audio unknown";
    std::string text;
    int samplerate=0,bitdepth=0,channels=0;
    double duration=0;
};

// FFprobe compact output escapes literal separators and line breaks in tags.
static std::vector<std::pair<std::string,std::string>> probe_fields(const std::string& data){
    std::vector<std::pair<std::string,std::string>> fields;
    std::string field;
    const auto finish=[&]{
        const size_t equals=field.find('=');
        if(equals!=std::string::npos)
            fields.emplace_back(lower(field.substr(0,equals)),field.substr(equals+1));
        field.clear();
    };
    for(size_t i=0;i<data.size();++i){
        char c=data[i];
        if(c=='\\'&&i+1<data.size()){
            c=data[++i];
            if(c=='n')c='\n';
            else if(c=='r')c='\r';
            else if(c=='t')c='\t';
            else if(c=='f'||c=='b')c=' ';
            field+=c;
        } else if(c=='|'||c=='\n')finish();
        else field+=c;
    }
    finish();
    return fields;
}

static constexpr const char* probe_tags=
    "title,artist,album,album_artist,track,disc,date,year,genre,composer,performer,bpm,comment,description,copyright,lyrics,lyrics-eng,encoder";
static std::optional<AudioMetadata> read_metadata(const std::string& path,int input,
                                                  const std::atomic<bool>* cancel){
    AudioMetadata info;
    const bool tracker=module_file(path);
    if(tracker){
        struct stat file{};
        if(fstat(input,&file)!=0||file.st_size<=0||file.st_size>64*1024*1024)return std::nullopt;
        std::istringstream response(capture({"/proc/self/exe","--module-info"},input,5s,cancel));
        response.imbue(std::locale::classic());
        TrackerInfo module;
        if(response>>module.duration>>module.channels>>std::quoted(module.format)>>std::quoted(module.text)){
            if(std::isfinite(module.duration)&&module.duration>0)info.duration=module.duration;
            info.channels=std::clamp(module.channels,0,max_tracker_channels);
            info.caption=std::move(module.format);
            info.text=normalize_info(module.text);
            return info;
        }
        if(cancelled(cancel))return std::nullopt;
    }

    const std::string entries="stream=codec_name,channels,sample_rate,bits_per_raw_sample,bits_per_sample:"
        "format=duration:format_tags="+std::string(probe_tags)+":stream_tags="+probe_tags;
    std::vector<std::string> command={"ffprobe","-v","error","-select_streams","a:0",
        "-show_entries",entries,"-of","compact=p=0:nk=0:escape=c"};
    append_media_input(command,path,true);
    const auto fields=probe_fields(capture(command,input,5s,cancel));
    std::string codec;
    int bits=0;
    for(const auto& [key,value]:fields){
        try{
            if(key=="duration"){
                const double seconds=std::stod(value);
                if(std::isfinite(seconds))info.duration=std::max(0.,seconds);
            }
            if(key=="codec_name")codec=value;
            if(key=="channels"&&!tracker)info.channels=std::clamp(std::stoi(value),0,64);
            if(key=="sample_rate")info.samplerate=std::stoi(value);
            if(key=="bits_per_raw_sample"&&value!="N/A")bits=std::stoi(value);
            if(key=="bits_per_sample"&&value!="N/A"&&bits==0)bits=std::stoi(value);
        }catch(...) {}
    }
    if(codec.empty())return std::nullopt;
    static constexpr std::array tags={
        std::pair{"title","Title"},std::pair{"artist","Artist"},std::pair{"album","Album"},
        std::pair{"album_artist","Album artist"},std::pair{"track","Track"},std::pair{"disc","Disc"},
        std::pair{"date","Date"},std::pair{"year","Year"},std::pair{"genre","Genre"},
        std::pair{"composer","Composer"},std::pair{"performer","Performer"},std::pair{"bpm","BPM"},
        std::pair{"encoder","Encoder"},std::pair{"copyright","Copyright"},
        std::pair{"comment","Comment"},std::pair{"description","Description"},
        std::pair{"lyrics","Lyrics"},std::pair{"lyrics-eng","Lyrics"}
    };
    std::string details;
    for(const auto& [tag,label]:tags){
        const std::string key=std::string("tag:")+tag;
        const auto found=std::find_if(fields.rbegin(),fields.rend(),[&](const auto& field){
            return field.first==key&&!trim(field.second).empty();
        });
        if(found!=fields.rend())
            details+=std::string(label)+": "+found->second.substr(0,8192)+'\n';
    }
    info.text=normalize_info(details);
    if(tracker){info.caption="Tracker module";return info;}
    info.bitdepth=bits;
    std::ostringstream display;
    if(bits>0)display<<bits<<"-bit ";
    else display<<codec<<" / ";
    if(info.samplerate>0){
        const double khz=info.samplerate/1000.;
        if(info.samplerate%1000==0)display<<int(khz);
        else display<<std::fixed<<std::setprecision(1)<<khz;
        display<<" kHz";
    }else display<<"unknown rate";
    info.caption=display.str();return info;
}
struct Playlist {
    std::vector<std::string> files;
    size_t selected=0, top=0;
    static constexpr size_t max_tracks=200000;
    void add_file(const std::string& input) {
        if(files.size()>=max_tracks||!valid_input_path(input))return;
        std::error_code ec;
        const fs::path path=fs::absolute(fs::u8path(input),ec);
        if(ec)return;
        if(fs::is_directory(path,ec)){
            std::vector<std::string> additions;
            fs::recursive_directory_iterator it(path,fs::directory_options::skip_permission_denied,ec),end;
            const size_t capacity=max_tracks-files.size();
            for(size_t scanned=0;it!=end&&scanned<500000&&additions.size()<capacity;++scanned,it.increment(ec)){
                if(ec)break;
                if(it.depth()>=32)it.disable_recursion_pending();
                if(it->is_regular_file(ec)&&audio_file(it->path())){
                    auto name=it->path().string();
                    if(valid_input_path(name))additions.push_back(std::move(name));
                }
            }
            std::sort(additions.begin(),additions.end());
            files.insert(files.end(),std::make_move_iterator(additions.begin()),
                         std::make_move_iterator(additions.end()));
            return;
        }
        if(!fs::is_regular_file(path,ec))return;
        const auto extension=lower(path.extension().string());
        if(extension==".m3u"||extension==".m3u8"){
            const LocalMedia input_file(path.string());
            struct stat info{};
            if(input_file.get()<0||fstat(input_file.get(),&info)!=0||
               info.st_size<=0||info.st_size>16*1024*1024)return;
            std::ifstream stream("/proc/self/fd/"+std::to_string(input_file.get()),std::ios::binary);
            std::string contents(size_t(info.st_size),'\0');
            stream.read(contents.data(),std::streamsize(contents.size()));
            contents.resize(size_t(stream.gcount()));
            if(contents.compare(0,3,"\xef\xbb\xbf")==0)contents.erase(0,3);
            std::istringstream lines(std::move(contents));
            std::string line;
            while(files.size()<max_tracks&&std::getline(lines,line)){
                line=trim(std::move(line));
                if(!valid_input_path(line)||line[0]=='#'||line.find("://")!=std::string::npos)continue;
                fs::path entry=fs::u8path(line);
                if(!entry.is_absolute())entry=path.parent_path()/entry;
                if(audio_file(entry)&&fs::is_regular_file(entry,ec)){
                    auto name=entry.lexically_normal().string();
                    if(valid_input_path(name))files.push_back(std::move(name));
                }
            }
        } else if(audio_file(path)&&valid_input_path(path.string())) {
            files.push_back(path.string());
        }
    }
    void remove_selected() {
        if(files.empty())return;
        selected=std::min(selected,files.size()-1);
        files.erase(files.begin()+selected);
        if(selected>=files.size()&&selected)--selected;
        top=std::min(top,selected);
    }
    bool save() const {
        const std::string dir=home_cfg();
        std::error_code ec;
        fs::create_directories(dir,ec);
        if(ec)return false;
        const TemporaryFile output(dir+"/.playlist-XXXXXX");
        if(output.get()<0||!write_all(output.get(),"#EXTM3U\n"))return false;
        for(const auto& name:files){
            if(valid_input_path(name)&&!write_all(output.get(),name+"\n"))return false;
        }
        return fsync(output.get())==0&&rename(output.name().c_str(),(dir+"/playlist.m3u8").c_str())==0;
    }
    void load() {add_file(home_cfg()+"/playlist.m3u8");}
    void ensure_visible(size_t visible) {
        if(files.empty()) {selected=top=0;return;}
        selected=std::min(selected,files.size()-1);
        if(selected<top) top=selected;
        if(selected-top>=visible) top=selected-(visible?visible-1:0);
        top=std::min(top, files.size()>visible?files.size()-visible:0);
    }
};
struct Biquad {
    // Audio EQ Cookbook peaking filter, normalized a0.
    double b0=1,b1=0,b2=0,a1=0,a2=0,z1=0,z2=0;
    void set(double hz,double db,int rate=STANDARD_RATE) {
        double A=std::pow(10,db/40), w=2*PI*hz/rate, alpha=std::sin(w)/2.0;
        double a0=1+alpha/A;
        b0=(1+alpha*A)/a0; b1=-2*std::cos(w)/a0; b2=(1-alpha*A)/a0;
        a1=-2*std::cos(w)/a0; a2=(1-alpha/A)/a0;
    }
    float process(float in) {
        double o=b0*in+z1;
        z1=b1*in-a1*o+z2; z2=b2*in-a2*o;
        if(std::abs(z1)<1e-25)z1=0;
        if(std::abs(z2)<1e-25)z2=0;
        return float(o);
    }
};
// Minimal ABI-compatible subset of SDL2's public audio types.
// We load the distro's shared SDL2 runtime at run time; no vendored SDL code.
using AudioCallback=void (*)(void*,unsigned char*,int);
struct AudioSpec {
    int frequency;
    uint16_t format;
    uint8_t channels, silence;
    uint16_t samples, padding;
    uint32_t size;
    AudioCallback callback;
    void* userdata;
};
class SDL {
    void* handle=nullptr;
public:
    int (*init)(uint32_t)=nullptr;
    void (*quit_subsystem)(uint32_t)=nullptr;
    uint32_t (*open)(const char*,int,const AudioSpec*,AudioSpec*,int)=nullptr;
    void (*close)(uint32_t)=nullptr;
    void (*pause)(uint32_t,int)=nullptr;
    const char* (*error)()=nullptr;
    bool load() {
        handle=dlopen("libSDL2-2.0.so.0",RTLD_NOW|RTLD_LOCAL);
        if(!handle) return false;
        auto get=[this](const char* name){return dlsym(handle,name);};
        init=reinterpret_cast<decltype(init)>(get("SDL_InitSubSystem"));
        quit_subsystem=reinterpret_cast<decltype(quit_subsystem)>(get("SDL_QuitSubSystem"));
        open=reinterpret_cast<decltype(open)>(get("SDL_OpenAudioDevice"));
        close=reinterpret_cast<decltype(close)>(get("SDL_CloseAudioDevice"));
        pause=reinterpret_cast<decltype(pause)>(get("SDL_PauseAudioDevice"));
        error=reinterpret_cast<decltype(error)>(get("SDL_GetError"));
        if(!init||!quit_subsystem||!open||!close||!pause||!error){dlclose(handle);handle=nullptr;return false;}
        auto set_hint=reinterpret_cast<int(*)(const char*,const char*)>(get("SDL_SetHint"));
        // This X11 application does not consume SDL_QUIT events, so SDL must
        // leave SIGINT/SIGTERM with the standard process handlers.
        if(set_hint)set_hint("SDL_NO_SIGNAL_HANDLERS","1");
        if(init(0x10)!=0){std::cerr<<"SDL audio: "<<error()<<"\n";dlclose(handle);handle=nullptr;return false;}
        return true;
    }
    ~SDL(){if(handle){quit_subsystem(0x10);dlclose(handle);}}
};
static int self_test();
struct PlayingTrack {
    size_t index;
    std::string file;
    AudioMetadata metadata;
    uint64_t first_frame;
    double seek;
    bool reported_played=false;
};
class Engine {
    static constexpr size_t SCOPE_BUFFER=FFT_N*2;
    int sample_rate=STANDARD_RATE;
    friend int self_test();
    SDL sdl;
    uint32_t device=0;
    std::thread decode_thread;
    std::atomic<bool> stopping{false}, paused{false}, complete{false}, running{false};
    std::atomic<bool> decoder_done{false};
    bool primed=false,loop_segment=false;
    uint64_t loop_track_start=0,displayed_start=0;
    bool displayed_track=false;
    uint64_t last_gap_boundary=0;
    size_t gap_remaining=0;
    std::deque<PlayingTrack> boundaries;
    std::mutex order_lock;
    std::vector<std::string> order;
    bool shuffle_order=false;
    std::mt19937 sequence_rng{std::random_device{}()};
    std::atomic<uint64_t> frames{0};
    std::vector<float> pcm=std::vector<float>(STANDARD_RATE*6);
    size_t read_at=0, write_at=0, stored=0;
    std::mutex pcm_lock;
    std::array<float,SCOPE_BUFFER> recent{},recent_left{},recent_right{};
    size_t cursor=0;
    std::mutex recent_lock;
    std::atomic<float> meter_l{0.f}, meter_r{0.f};
    std::atomic<int> pitch_percent{0},speed_percent{0};
    std::atomic<bool> vinyl_enabled{false};
    bool adeclick_available=false;
    bool rubberband_available=false;
    bool module_available=false;
    std::array<Biquad,10> left{},right{};
    std::array<int,11> old_levels{};
    bool old_enabled=false;
    std::string error_text;
public:
    std::array<std::atomic<int>,11> eq;
    std::atomic<int> volume{85};
    std::atomic<bool> eq_on{true}, playlist_gap{false};
    std::atomic<double> start_offset{0}, track_duration{0};
    Engine(){for(auto& x:eq)x.store(0);old_levels.fill(999);}
    ~Engine(){stop();}
    bool backend_ready() {
        auto filters=capture({"ffmpeg","-hide_banner","-filters"});
        rubberband_available=filters.find("rubberband")!=std::string::npos;
        adeclick_available=filters.find("adeclick")!=std::string::npos;
        module_available=capture({"ffmpeg","-hide_banner","-demuxers"}).find(" libopenmpt ")!=std::string::npos;
        return sdl.load();
    }
    bool has_module_support() const{return module_available;}
    bool has_pitch_support() const{return rubberband_available;}
    bool has_vinyl_support() const{return adeclick_available;}
    int speed() const{return speed_percent.load();}
    int set_speed(int amount){return speed_percent.exchange(std::clamp(amount,-15,15));}
    bool vinyl() const{return vinyl_enabled.load();}
    void set_vinyl(bool enabled){vinyl_enabled.store(enabled&&adeclick_available);}
    int pitch() const{return pitch_percent.load();}
    int set_pitch(int value){return pitch_percent.exchange(std::clamp(value,-15,15));}
    std::string backend_error() const{return error_text;}
    int output_rate() const{return sample_rate;}
    void set_output_rate(int rate){
        if((rate!=STANDARD_RATE&&rate!=MID_RATE&&rate!=HIGH_RATE)||rate==sample_rate)return;
        stop(); // The decoder and callback read a stable rate until both stop.
        sample_rate=rate;
        pcm.resize(size_t(rate)*6);
    }
    bool test_output(){
        if(!open_audio())return false;
        sdl.close(device);
        device=0;
        return true;
    }
    bool ended() const{return complete.load();}
    bool active() const{return running.load();}
    bool is_paused() const{return paused.load();}
    double position() const{
        const uint64_t played=frames.load();
        return start_offset.load()+double(played-std::min(played,displayed_start))/sample_rate*
            (1.+speed_percent.load()/100.);
    }
    std::array<float,FFT_N> sample_snapshot() {
        std::lock_guard<std::mutex> g(recent_lock);
        std::array<float,FFT_N> snapshot{};
        for(int i=0;i<FFT_N;i++)snapshot[i]=recent[(cursor+SCOPE_BUFFER-FFT_N+i)%SCOPE_BUFFER];
        return snapshot;
    }
    std::array<float,2> meter_snapshot() const {
        return {meter_l.load(),meter_r.load()};
    }
    std::array<std::pair<float,float>,FFT_N> stereo_snapshot(){
        std::lock_guard<std::mutex> g(recent_lock);
        std::array<std::pair<float,float>,FFT_N> result{};
        for(int i=0;i<FFT_N;i++){
            auto at=(cursor+SCOPE_BUFFER-FFT_N+i)%SCOPE_BUFFER;
            result[size_t(i)]={recent_left[at],recent_right[at]};
        }
        return result;
    }
    void set_order(const std::vector<std::string>& files,bool shuffled){
        std::lock_guard<std::mutex> guard(order_lock);
        order=files;
        shuffle_order=shuffled;
    }
    void set_loop_segment(bool enabled){
        std::lock_guard<std::mutex> guard(pcm_lock);
        loop_segment=enabled;
        loop_track_start=displayed_start;
    }
    std::optional<PlayingTrack> take_track_change(std::vector<std::string>& heard){
        std::lock_guard<std::mutex> guard(pcm_lock);
        const uint64_t played=frames.load();
        while(!boundaries.empty()){
            auto& first=boundaries.front();
            if(first.first_frame<played&&!first.reported_played){
                heard.push_back(first.file);
                first.reported_played=true;
            }
            if(boundaries.size()<2||boundaries[1].first_frame>=played)break;
            boundaries.pop_front();
        }
        if(boundaries.empty()||(displayed_track&&boundaries.front().first_frame==displayed_start))
            return std::nullopt;
        const auto& track=boundaries.front();
        displayed_start=track.first_frame;
        displayed_track=true;
        start_offset.store(track.seek);
        track_duration.store(track.metadata.duration);
        return track;
    }
    void pause_toggle() {
        if(!running.load())return;
        bool next=!paused.load();paused.store(next);
        if(device)sdl.pause(device,next?1:0);
    }
    void stop() {
        stopping.store(true);paused.store(false);running.store(false);
        if(decode_thread.joinable())decode_thread.join();
        if(device){sdl.close(device);device=0;}
        {
            std::lock_guard<std::mutex> g(pcm_lock);
            read_at=write_at=stored=0;
            boundaries.clear();
            primed=loop_segment=displayed_track=false;
            displayed_start=loop_track_start=last_gap_boundary=0;
            gap_remaining=0;
        }
        {std::lock_guard<std::mutex> g(recent_lock);recent.fill(0);
            recent_left.fill(0);recent_right.fill(0);cursor=0;}
        meter_l.store(0.f);meter_r.store(0.f);
        complete.store(false);decoder_done.store(false);frames.store(0);
        old_levels.fill(999);old_enabled=false;
        left={};right={};
    }
    bool start(size_t index,double seek=0,bool repeat_segment=false,bool start_paused=false) {
        stop();
        if(index>=order.size()||!open_audio())return false;
        const std::string file=order[index];
        stopping.store(false);
        paused.store(start_paused);
        frames.store(0);
        start_offset.store(seek);
        track_duration.store(0);
        loop_segment=repeat_segment;
        running.store(true);
        decode_thread=std::thread([this,index,file,seek]{decode_order(index,file,seek);});
        if(!start_paused)sdl.pause(device,0);
        return true;
    }
private:
    bool open_audio(){
        error_text.clear();
        AudioSpec desired{};
        desired.frequency=sample_rate;
        desired.format=0x8120; // AUDIO_F32LSB (IEEE float32 little-endian)
        desired.channels=2;
        desired.samples=uint16_t(512*(sample_rate/STANDARD_RATE));
        desired.callback=&Engine::audio_callback;
        desired.userdata=this;
        AudioSpec obtained{};
        device=sdl.open(nullptr,0,&desired,&obtained,0);
        if(!device){
            error_text=std::string("Audio device: ")+sdl.error();
            return false;
        }
        if(obtained.frequency!=sample_rate||obtained.channels!=2||obtained.format!=desired.format){
            error_text="Audio device did not accept the requested format";
            sdl.close(device);device=0;
            return false;
        }
        return true;
    }
    static void audio_callback(void* userdata,unsigned char* stream,int bytes) {
        auto* self=static_cast<Engine*>(userdata);
        self->render(reinterpret_cast<float*>(stream),size_t(std::max(0,bytes))/sizeof(float));
    }
    void render(float* out,size_t float_count) {
        std::fill(out,out+float_count,0.f);
        if(stopping.load()||paused.load()||complete.load())return;
        size_t n=0;
        bool drained=false;
        {
            std::lock_guard<std::mutex> lock(pcm_lock);
            if(!primed){
                if(stored<size_t(sample_rate)&&!decoder_done.load())return;
                primed=true;
            }
            size_t available=std::min(float_count,stored)&~size_t(1);
            bool at_loop_boundary=false;
            if(loop_segment){
                const auto next=std::find_if(boundaries.begin(),boundaries.end(),[this](const auto& track){
                    return track.first_frame>loop_track_start;
                });
                if(next!=boundaries.end()){
                    const uint64_t played=frames.load();
                    const uint64_t left=next->first_frame-std::min(played,next->first_frame);
                    if(left<=available/2){
                        available=size_t(left)*2;
                        at_loop_boundary=true;
                    }
                }
            }
            const size_t ready=available;
            const bool gaps=playlist_gap.load()&&!loop_segment;
            if(!gaps)gap_remaining=0;
            else {
                // Keep the gap on the output clock. The source position and
                // track boundary advance only as actual source PCM is heard.
                const uint64_t start=frames.load();
                auto next=std::lower_bound(boundaries.begin(),boundaries.end(),start,
                    [](const PlayingTrack& track,uint64_t frame){return track.first_frame<frame;});
                while(n+1<float_count){
                    const uint64_t position=start+(ready-available)/2;
                    if(next!=boundaries.end()&&next->first_frame==position){
                        if(position>last_gap_boundary){
                            last_gap_boundary=position;
                            gap_remaining=size_t(sample_rate)/2;
                        }
                        ++next;
                    }
                    if(gap_remaining){
                        const size_t count=std::min(gap_remaining,(float_count-n)/2);
                        // Incoming PCM is finite. Mark intentional silence so
                        // it can bypass EQ and stay silent at the output.
                        std::fill_n(out+n,count*2,std::numeric_limits<float>::quiet_NaN());
                        n+=count*2;
                        gap_remaining-=count;
                    } else {
                        size_t count=std::min(available,(float_count-n)&~size_t(1));
                        if(next!=boundaries.end())count=std::min(count,size_t(next->first_frame-position)*2);
                        if(!count)break;
                        for(size_t i=0;i<count;++i){
                            out[n++]=pcm[read_at];
                            read_at=(read_at+1)%pcm.size();
                        }
                        available-=count;
                    }
                }
            }
            const size_t consumed=gaps?ready-available:ready;
            if(!gaps){
                for(size_t i=0;i<consumed;++i){out[i]=pcm[read_at];read_at=(read_at+1)%pcm.size();}
                n=consumed;
            }
            stored-=consumed;
            frames.fetch_add(consumed/2);
            drained=at_loop_boundary||(stored==0&&decoder_done.load());
        }
        bool enabled=eq_on.load();
        int settings[11];for(int i=0;i<11;i++)settings[i]=eq[i].load();
        for(int j=0;j<10;j++)if(settings[j+1]!=old_levels[j+1]||enabled!=old_enabled){
            left[j].set(FREQ[j],enabled?settings[j+1]:0,sample_rate);
            right[j].set(FREQ[j],enabled?settings[j+1]:0,sample_rate);
        }
        std::copy(settings,settings+11,old_levels.begin());
        old_enabled=enabled;
        double pre=std::pow(10.,double(enabled?settings[0]:0)/20.);
        double gain=volume.load()/100.0*pre;
        std::array<float,1024> visual{},visual_l{},visual_r{};
        const size_t got=n/2,visual_step=size_t(sample_rate/STANDARD_RATE);
        size_t visual_count=0;
        float max_l=0.f,max_r=0.f;
        for(size_t i=0;i<got;i++){
            float l=out[i*2],r=out[i*2+1];
            const bool silence=std::isnan(l);
            if(silence)l=r=0.f;
            for(int k=0;k<10;k++){l=left[k].process(l);r=right[k].process(r);}
            // Preamp and volume after filters; clamp prevents clipping.
            l=silence?0.f:float(std::clamp(double(l)*gain,-1.0,1.0));
            r=silence?0.f:float(std::clamp(double(r)*gain,-1.0,1.0));
            out[i*2]=l;out[i*2+1]=r;
            max_l=std::max(max_l,std::abs(l));max_r=std::max(max_r,std::abs(r));
            if(i%visual_step==0&&visual_count<visual.size()){
                visual[visual_count]=std::abs(l)>=std::abs(r)?l:r;
                visual_l[visual_count]=l;
                visual_r[visual_count++]=r;
            }
        }
        // Stereo measurements are taken AFTER the EQ, preamp and volume.
        // Callback-level attack, 150-250ms-like release via exponential decay.
        meter_l.store(std::max(max_l,meter_l.load()*0.92f));
        meter_r.store(std::max(max_r,meter_r.load()*0.92f));
        if(visual_count){
            std::lock_guard<std::mutex> lock(recent_lock);
            for(size_t i=0;i<visual_count;i++){
                recent[cursor]=visual[i];
                recent_left[cursor]=visual_l[i];
                recent_right[cursor]=visual_r[i];
                cursor=(cursor+1)%SCOPE_BUFFER;
            }
        }
        if(drained){
            running.store(false);
            complete.store(true);
        }
    }
    uint64_t decode(PlayingTrack track,int input) {
        int fds[2];
        if(stopping.load()||pipe2(fds,O_CLOEXEC)!=0)return 0;
        const double seek=track.seek;
        uint64_t decoded=0;
        std::ostringstream off;off<<std::fixed<<seek;
        std::vector<std::string> args={"ffmpeg","-hide_banner","-loglevel","error","-nostdin","-ss",off.str()};
        append_media_input(args,track.file,false,sample_rate);
        args.insert(args.end(),{"-vn","-sn","-dn"});
        std::vector<std::string> stages;
        if(vinyl_enabled.load()&&adeclick_available)
            stages.push_back("adeclick=window=55:overlap=75:arorder=2:threshold=3:burst=2");
        const int speed=speed_percent.load();
        if(speed!=0){
            // Deck-speed effect: changing sample rate affects BOTH pitch
            // and duration. Restore the output rate after the rate change.
            const auto rate=std::to_string(sample_rate);
            stages.push_back("aresample="+rate);
            stages.push_back("asetrate="+std::to_string(sample_rate*(100+speed)/100));
            stages.push_back("aresample="+rate);
        }
        const int pitch=pitch_percent.load();
        if(pitch && rubberband_available){
            char value[120];
            std::snprintf(value,sizeof(value),
                "rubberband=tempo=1:pitch=%.5f:formant=preserved",1.+pitch/100.);
            stages.push_back(value);
        }
        if(!stages.empty()){
            std::string filters;
            for(const auto& step:stages){if(!filters.empty())filters+=",";filters+=step;}
            args.insert(args.end(),{"-af",filters});
        }
        args.insert(args.end(),{"-f","f32le","-acodec","pcm_f32le",
                                "-ar",std::to_string(sample_rate),"-ac","2","pipe:1"});
        const pid_t child=spawn(args,input,fds[1]);
        close(fds[1]);
        if(child<0){close(fds[0]);return 0;}
        std::array<unsigned char,8192+8> data{};
        size_t carry=0;
        pollfd output{fds[0],POLLIN,0};
        auto idle_deadline=Clock::now()+8s;
        bool eof=false;
        while(!stopping.load()&&Clock::now()<idle_deadline) {
            // Keep just under three seconds of PCM available for the next decoder.
            bool room=false;
            {
                std::lock_guard<std::mutex> lock(pcm_lock);
                room=(pcm.size()-stored>=8192);
            }
            if(!room){
                idle_deadline=Clock::now()+8s;
                std::this_thread::sleep_for(3ms);
                continue;
            }
            const int ready=poll(&output,1,40);
            if(ready<0&&errno!=EINTR)break;
            if(ready<=0)continue;
            const ssize_t count=read(fds[0],data.data()+carry,8192);
            if(count<0&&errno==EINTR)continue;
            if(count<=0){eof=count==0;break;}
            idle_deadline=Clock::now()+8s;
            size_t available=carry+size_t(count),valid=available-(available%8);
            {
                std::lock_guard<std::mutex> lock(pcm_lock);
                if(!decoded&&valid)boundaries.push_back(track);
                for(size_t i=0;i<valid;i+=4){
                    float x;std::memcpy(&x,data.data()+i,sizeof(float));
                    pcm[write_at]=std::isfinite(x)?std::clamp(x,-32.f,32.f):0.f;
                    write_at=(write_at+1)%pcm.size();
                }
                stored+=valid/4;
                decoded+=valid/8;
            }
            carry=available-valid;
            if(carry)std::memmove(data.data(),data.data()+valid,carry);
        }
        close(fds[0]);
        finish_child(child,eof?Clock::now()+1s:Clock::now(),&stopping);
        return decoded;
    }
    void decode_order(size_t index,std::string file,double seek){
        uint64_t written=0;
        size_t failures=0;
        while(!stopping.load()){
            const LocalMedia input(file);
            uint64_t decoded=0;
            if(input.get()>=0&&(!module_file(file)||module_available)){
                const auto metadata=read_metadata(file,input.get(),&stopping);
                if(metadata)decoded=decode({index,file,*metadata,written,seek},input.get());
            }
            written+=decoded;
            failures=decoded?0:failures+1;
            std::lock_guard<std::mutex> guard(order_lock);
            if(order.empty()||failures>=order.size())break;
            if(index>=order.size()||order[index]!=file){
                const auto found=std::find(order.begin(),order.end(),file);
                index=found==order.end()?order.size()-1:size_t(found-order.begin());
            }
            if(shuffle_order&&order.size()>1&&decoded){
                std::uniform_int_distribution<size_t> pick(0,order.size()-2);
                size_t choice=pick(sequence_rng);
                index=choice+(choice>=index);
            } else {
                index=(index+1)%order.size();
            }
            file=order[index];
            seek=0;
        }
        decoder_done.store(true);
    }
};
static std::array<float,24> spectrum(const std::array<float,FFT_N>& samples) {
    std::array<std::complex<double>,FFT_N> v;
    for(int i=0;i<FFT_N;i++)v[i]=std::complex<double>(samples[i]*(.5-.5*std::cos(2*PI*i/(FFT_N-1))),0);
    for(int i=1,j=0;i<FFT_N;i++){
        int bit=FFT_N>>1;for(;j&bit;bit>>=1)j^=bit;
        j^=bit;if(i<j)std::swap(v[i],v[j]);
    }
    for(int len=2;len<=FFT_N;len<<=1){
        std::complex<double> wlen=std::polar(1.0,-2*PI/len);
        for(int i=0;i<FFT_N;i+=len){
            std::complex<double> w=1;
            for(int j=0;j<len/2;j++){auto a=v[i+j],b=v[i+j+len/2]*w;
                v[i+j]=a+b;v[i+j+len/2]=a-b;w*=wlen;}
        }
    }
    std::array<float,24> result{};
    for(int k=0;k<24;k++) {
        int lo=std::max(1,int(40*std::pow(450.,double(k)/24)*FFT_N/STANDARD_RATE));
        int hi=std::min(FFT_N/2-1,int(40*std::pow(450.,double(k+1)/24)*FFT_N/STANDARD_RATE)+1);
        double peak=0;
        for(int i=lo;i<=hi;i++)peak=std::max(peak,std::abs(v[i]));
        result[k]=float(std::clamp((20*std::log10(peak/FFT_N+1e-6)+65)/65,0.0,1.0));
    }
    return result;
}


static unsigned long blend_rgb(unsigned long a,unsigned long b,float t){
    auto ch=[&](int shift,unsigned long v){return int((v>>shift)&255);};
    int ar=ch(16,a),ag=ch(8,a),ab=ch(0,a);
    int br=ch(16,b),bg=ch(8,b),bb=ch(0,b);
    int r=int(ar+(br-ar)*t),g=int(ag+(bg-ag)*t),bl=int(ab+(bb-ab)*t);
    return (static_cast<unsigned long>(r&255)<<16)|(static_cast<unsigned long>(g&255)<<8)|static_cast<unsigned long>(bl&255);
}
struct Theme {
    unsigned long bg,frame,head,button,hover,txt,dim,green,blue,yellow,bar;
    unsigned long edge,shadow,metal,glass,cyan,bright,slot,low,accent,red,amber;
};
struct ScopeGrid { int rows,columns; };

static ScopeGrid choose_scope_grid(int channels) {
    constexpr int max_columns=8,max_rows=8;
    const int count=std::clamp(channels,1,max_scope_channels);
    switch(count){
    case 6:return {3,2};
    case 8:return {2,4};
    case 16:return {2,8};
    case 24:return {4,6};
    case 28:return {7,4};
    case 32:return {8,4};
    default:break;
    }
    const int fewest_rows=(count+max_columns-1)/max_columns;
    // Prefer complete rows and give the waveforms as much height as possible.
    for(int rows=fewest_rows;rows<=std::min(count,max_rows);++rows){
        if(count%rows==0)return {rows,count/rows};
    }
    return {fewest_rows,(count+fewest_rows-1)/fewest_rows};
}

struct App {
    enum VisualMode { VIS_SCOPE=0, VIS_SPECTRUM=1, VIS_SPECTROGRAM=2, VIS_VU=3, VIS_PHASE=4, VIS_INFO=5 };
    Display* d=nullptr;
    int screen=0;
    Window main=0,eq_win=0,list_win=0,scopes_win=0,focused=0;
    static constexpr size_t scopes_panel=2,panel_count=3;
    static constexpr int default_panel_height=200,old_panel_height=257;
    static constexpr int min_eq_height=172,min_scopes_height=140;
    static constexpr int resize_grip_height=8,eq_slider_top=112;
    static constexpr int panel_toggle_y=124,panel_toggle_height=18;
    static constexpr std::array<size_t,panel_count> toggle_panels={scopes_panel,0,1};
    static constexpr std::array<int,panel_count> toggle_offsets={282,215,122};
    static constexpr std::array<int,panel_count> toggle_widths={62,88,79};
    static constexpr std::array<const char*,panel_count> toggle_labels={"Scopes","Equalizer","Playlist"};
    std::array<Window,panel_count> floating_panels{},embedded_panels{};
    Window keyboard_panel=0;
    std::array<bool,panel_count> docked{},floating_ready{};
    int player_window_width=520,player_window_height=190;
    std::pair<int,int> observed_player_size{520,190};
    std::optional<std::pair<int,int>> player_resize;
    std::chrono::steady_clock::time_point player_resize_deadline{};
    int floating_eq_width=520,floating_playlist_width=520,floating_playlist_height=360;
    bool playlist_below_eq=false,playlist_with_eq=false;
    Window playlist_parent=0;
    int observed_eq_height=default_panel_height;
    std::optional<int> eq_resize_height;
    std::chrono::steady_clock::time_point eq_resize_deadline{};
    struct PanelResize {size_t panel;int height,root_y;};
    std::optional<PanelResize> panel_resize;
    GC gc=0; XFontStruct* font=nullptr;XFontSet font_set=nullptr;
    Atom wm_delete=0;
    Theme t{};
    Engine engine;
    Playlist playlist;
    bool alive=true, show_eq=true, show_list=true, show_scopes=false, shuffle=false;
    bool dragging_eq=false,dragging_pitch=false,dragging_speed=false;
    int speed_preview=0;
    AudioMetadata current_meta{};
    bool loop_enabled=false,loop_a_set=false,loop_b_set=false;
    double loop_a=0.,loop_b=0.;
    std::thread export_worker;
    std::atomic<bool> closing{false};
    std::future<std::string> file_picker;
    std::future<double> loop_search;
    uint64_t loop_revision=0,search_revision=0;
    std::atomic<int> export_status{0}; // 0 idle, 1 running, 2 saved, -1 failed
    int pitch_preview=0;
    int drag_band=0;
    int mw=520,mh=190,ew=520,eh=default_panel_height,lw=520,lh=360;
    int mx=120,my=85,ex=120,ey=298,lx=650,ly=85,sx=120,sy=580;
    std::chrono::steady_clock::time_point last_click{};
    size_t click_track=size_t(-1), playing_index=size_t(-1);
    std::optional<std::pair<size_t,double>> resume;
    std::unordered_set<std::string> played_files;
    VisualMode visual_mode=VIS_SPECTRUM;
    ScopeStream scope_stream;
    std::string scope_file;
    int floating_scopes_width=520,scopes_height=default_panel_height;
    bool scopes_mapped=false,player_mapped=false;
    std::string info_text;
    std::vector<std::string> info_lines;
    int info_width=0;
    Clock::time_point info_scroll_since{};
    std::array<float,24> level{},peak{};
    std::array<std::array<float,24>,160> spectrogram{};
    size_t spectrogram_pos=0;
    std::chrono::steady_clock::time_point last_spectrogram_tick{};
    std::array<float,2> vu_level{0.f,0.f},vu_peak{0.f,0.f};
    std::array<unsigned,2> vu_hold{{0,0}};
    std::array<Pixmap,4> buffers{};
    std::array<int,4> bufw{},bufh{};
    bool drop_hover=false,drop_plays=false;
    Atom xdnd_aware=0,xdnd_enter=0,xdnd_position=0,xdnd_status=0,xdnd_drop=0;
    Atom xdnd_leave=0,xdnd_finished=0,xdnd_selection=0,xdnd_action_copy=0;
    Atom xdnd_type_list=0,uri_list=0,plain_text=0,drop_property=0,incr=0;
    Window drop_source=0,drop_target=0;
    Atom drop_type=0;
    static constexpr unsigned long max_drop_bytes=1024*1024;
    bool drop_incr=false;
    Clock::time_point drop_deadline{};
    std::string drop_buffer;
    std::chrono::steady_clock::time_point last_raise{};
    Window last_raised=0;
    std::mt19937 rng{std::random_device{}()};
    std::string note="Drop files or select Add";
    std::string output_warning;
    Clock::time_point output_warning_until{};
    unsigned long color(const char* hex) {
        XColor exact{},screen_color{};
        if(XAllocNamedColor(d,DefaultColormap(d,screen),hex,&screen_color,&exact))return screen_color.pixel;
        return WhitePixel(d,screen);
    }
    static int handle_x_error(Display* display,XErrorEvent* event){
        // A drag source can close before its property is read or a reply is sent.
        if(event->error_code==BadWindow)return 0;
        char explanation[256]{};
        XGetErrorText(display,event->error_code,explanation,sizeof(explanation));
        std::cerr<<"X11: "<<explanation<<" (request "<<int(event->request_code)<<")\n";
        return 0;
    }
    bool init() {
        d=XOpenDisplay(nullptr);
        if(!d) {std::cerr<<"Unable to open X11 display. Run from a graphical session.\n";return false;}
        XSetErrorHandler(handle_x_error);
        screen=DefaultScreen(d);
        t={color("#181125"),color("#694c91"),color("#251c39"),color("#493068"),
           color("#7551a3"),color("#faf5ff"),color("#c9b9dd"),color("#ccabff"),
           color("#65448a"),color("#ffe0a3"),color("#251c39"),
           color("#956ac7"),color("#130d1e"),color("#805ab2"),color("#191127"),
           color("#99ddff"),color("#f5eaff"),color("#352649"),
           color("#211830"),color("#b98af5"),color("#ff8192"),color("#ffbc78")};
        auto root=RootWindow(d,screen);
        main=XCreateSimpleWindow(d,root,mx,my,mw,mh,1,t.frame,t.bg);
        eq_win=XCreateSimpleWindow(d,root,ex,ey,ew,eh,1,t.frame,t.bg);
        list_win=XCreateSimpleWindow(d,root,lx,ly,lw,lh,1,t.frame,t.bg);
        sy=std::min(sy,std::max(0,DisplayHeight(d,screen)-scopes_height-48));
        scopes_win=XCreateSimpleWindow(d,root,sx,sy,floating_scopes_width,scopes_height,1,t.frame,t.bg);
        XStoreName(d,scopes_win,"chinAMP - Channel scopes");
        floating_panels={eq_win,list_win,scopes_win};
        embedded_panels={
            XCreateSimpleWindow(d,main,0,mh,ew,eh,0,t.frame,t.bg),
            XCreateSimpleWindow(d,main,mw,0,lw,lh,0,t.frame,t.bg),
            XCreateSimpleWindow(d,main,0,mh,mw,scopes_height,0,t.frame,t.bg)};
        playlist_parent=main;
        XStoreName(d,embedded_panels[0],"chinAMP - Equalizer");
        XStoreName(d,embedded_panels[1],"chinAMP - Playlist");
        XStoreName(d,embedded_panels[scopes_panel],"chinAMP - Channel scopes");
        for(Window w:embedded_panels)
            XSelectInput(d,w,ExposureMask|ButtonPressMask|ButtonReleaseMask|
                         PointerMotionMask|KeyPressMask|FocusChangeMask|PropertyChangeMask|
                         (w==embedded_panels[scopes_panel]?StructureNotifyMask:0));
        XStoreName(d,main,"chinAMP - Player");
        XStoreName(d,eq_win,"chinAMP - Equalizer");
        XStoreName(d,list_win,"chinAMP - Playlist");
        wm_delete=XInternAtom(d,"WM_DELETE_WINDOW",False);
        for(Window w:{main,eq_win,list_win,scopes_win}) {
            XSetWMProtocols(d,w,&wm_delete,1);
            XSelectInput(d,w,ExposureMask|ButtonPressMask|ButtonReleaseMask|
                         PointerMotionMask|KeyPressMask|StructureNotifyMask|
                         FocusChangeMask|PropertyChangeMask);
        }
        XSizeHints hints{};hints.flags=PMinSize;hints.min_width=480;hints.min_height=185;
        XSetWMNormalHints(d,main,&hints);
        hints.min_width=480;hints.min_height=min_eq_height;
        XSetWMNormalHints(d,eq_win,&hints);
        hints.min_height=min_scopes_height;
        XSetWMNormalHints(d,scopes_win,&hints);
        hints.min_width=400;hints.min_height=185;XSetWMNormalHints(d,list_win,&hints);
        // ICCCM client leader + shared window group for KWin taskbar grouping.
        Atom leader=XInternAtom(d,"WM_CLIENT_LEADER",False);
        for(Window w:{main,eq_win,list_win,scopes_win}){
            XChangeProperty(d,w,leader,XA_WINDOW,32,PropModeReplace,
                            reinterpret_cast<const unsigned char*>(&main),1);
            XClassHint class_hint{};
            class_hint.res_name=const_cast<char*>("chinamp");
            class_hint.res_class=const_cast<char*>("chinAMP");
            XSetClassHint(d,w,&class_hint);
            XWMHints* wm=XAllocWMHints();
            if(wm){wm->flags=InputHint|WindowGroupHint;wm->input=True;wm->window_group=main;XSetWMHints(d,w,wm);XFree(wm);}
        }
        init_dnd();
        // Minimal purpose-made waveform icon to replace KDE's generic X icon.
        Atom icon_atom=XInternAtom(d,"_NET_WM_ICON",False);
        std::array<unsigned long,32*32+2> wmicon{};
        wmicon[0]=32;wmicon[1]=32;
        const int waveform[32]={15,15,15,13,9,15,19,11,6,12,22,14,10,5,12,18,
                               24,14,9,16,20,8,12,17,21,14,12,7,15,15,15,15};
        for(int y=0;y<32;y++)for(int x=0;x<32;x++){
            unsigned long pixel=0xff251c39UL;
            if(x<2||x>=30||y<2||y>=30)pixel=0xff956ac7UL;
            else if(std::abs(y-waveform[x])<=1)pixel=0xffccabffUL;
            wmicon[size_t(2+y*32+x)]=pixel;
        }
        for(Window w:{main,eq_win,list_win,scopes_win})
            XChangeProperty(d,w,icon_atom,XA_CARDINAL,32,PropModeReplace,
                            reinterpret_cast<const unsigned char*>(wmicon.data()),
                            static_cast<int>(wmicon.size()));
        gc=XCreateGC(d,main,0,nullptr);
        font=XLoadQueryFont(d,"9x15bold");
        if(!font)font=XLoadQueryFont(d,"fixed");
        if(font) XSetFont(d,gc,font->fid);
        char** missing=nullptr;int missing_count=0;char* defaults=nullptr;
        font_set=XCreateFontSet(d,
            "-*-helvetica-medium-r-normal--14-*-*-*-*-*-*-*,9x15,fixed",
            &missing,&missing_count,&defaults);
        if(missing)XFreeStringList(missing);
        playlist.load();
        return true;
    }
    void show_windows() {
        // Initialize docking from client origins, including the X11 border.
        std::tie(mx,my)=root_position(main,mx,my);
        std::tie(ex,ey)=root_position(floating_panels[0],ex,ey);
        std::tie(lx,ly)=root_position(floating_panels[1],lx,ly);
        std::tie(sx,sy)=root_position(floating_panels[scopes_panel],sx,sy);

        frame_extents_atom=XInternAtom(d,"_NET_FRAME_EXTENTS",False);

        // Accept window moves only once decoder and audio setup has finished.
        XMapWindow(d,main);
        if(show_eq)XMapWindow(d,eq_win);
        if(show_list)XMapWindow(d,list_win);
        if(show_scopes)XMapWindow(d,scopes_win);
        XFlush(d);
    }
    void fill(Window w,int x,int y,int width,int height,unsigned long c) {
        if(width<1||height<1)return;
        XSetForeground(d,gc,c);XFillRectangle(d,w,gc,x,y,unsigned(width),unsigned(height));
    }
    void line(Window w,int x1,int y1,int x2,int y2,unsigned long c) {
        XSetForeground(d,gc,c);XDrawLine(d,w,gc,x1,y1,x2,y2);
    }
    int text_width(const std::string& value) const {
        if(font_set)return Xutf8TextEscapement(font_set,value.c_str(),int(value.size()));
        if(font)return XTextWidth(font,value.c_str(),int(value.size()));
        return int(value.size())*8;
    }
    std::string fit(const std::string& s,int width) {
        if(width<=0)return {};
        if(text_width(s)<=width)return s;
        if(text_width("...")>width)return {};
        size_t len=s.size();
        while(len>0 && text_width(s.substr(0,len)+"...")>width){
            // Never split a UTF-8 code point.
            --len;
            while(len>0 && (static_cast<unsigned char>(s[len])&0xc0)==0x80)--len;
        }
        return s.substr(0,len)+"...";
    }
    void text(Window w,int x,int y,std::string s,unsigned long c,int available=3000) {
        s=fit(s,available);
        XSetForeground(d,gc,c);
        if(font_set)Xutf8DrawString(d,w,font_set,gc,x,y,s.c_str(),int(s.size()));
        else XDrawString(d,w,gc,x,y,s.c_str(),int(s.size()));
    }
    void scroll_text(Window w,int x,int y,const std::string& label,unsigned long color,int width) {
        if(width<=0)return;
        const int overflow=text_width(label)-width;
        if(overflow<=0){text(w,x,y,label,color,width);return;}
        // Pause at both ends so the beginning and end can be read in place.
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const int span=overflow+50;
        const int phase=int((ms/40)%(2*span));
        const int offset=std::clamp(std::min(phase,2*span-phase)-25,0,overflow);
        XRectangle clip{short(x),short(y-16),static_cast<unsigned short>(width),20};
        XSetClipRectangles(d,gc,0,0,&clip,1,Unsorted);
        text(w,x-offset,y,label,color,text_width(label));
        XSetClipMask(d,gc,None);
    }
    void set_visual_mode(VisualMode mode) {
        visual_mode=mode;
        if(mode==VIS_INFO)info_scroll_since=Clock::now();
    }
    int scope_count() const {
        return engine.active()?std::min(scope_stream.note_channels().value_or(current_meta.channels),
                                        max_scope_channels):0;
    }
    void draw_info(Window w,int x,int y,int width,int height) {
        if(width<=0||height<=0)return;
        if(info_text!=current_meta.text||info_width!=width){
            info_text=current_meta.text;
            info_width=width;
            info_lines.clear();
            std::istringstream input(info_text);
            for(std::string row;std::getline(input,row);){
                size_t start=0;
                while(start<row.size()){
                    size_t end=start,last_space=std::string::npos;
                    while(end<row.size()){
                        size_t next=end+1;
                        while(next<row.size()&&(static_cast<unsigned char>(row[next])&0xc0)==0x80)++next;
                        if(end>start&&text_width(row.substr(start,next-start))>width)break;
                        if(row[end]==' ')last_space=end;
                        end=next;
                    }
                    if(end<row.size()&&last_space!=std::string::npos&&last_space>start)end=last_space;
                    info_lines.push_back(row.substr(start,end-start));
                    start=row.find_first_not_of(' ',end);
                }
                if(row.empty())info_lines.emplace_back();
            }
            info_scroll_since=Clock::now();
        }
        if(info_lines.empty()){
            text(w,x,y+13,"No track information",t.txt,width);
            return;
        }
        constexpr int line_height=16;
        constexpr int pixels_per_second=20;
        const int total=int(info_lines.size())*line_height;
        const int period=total+line_height;
        int offset=0;
        if(total>height){
            const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-info_scroll_since);
            const auto cycle_ms=period*1000/pixels_per_second+1200;
            offset=int(std::max<int64_t>(0,elapsed.count()%cycle_ms-1200)*pixels_per_second/1000);
        }
        XRectangle clip{short(x),short(y),static_cast<unsigned short>(width),static_cast<unsigned short>(height)};
        XSetClipRectangles(d,gc,0,0,&clip,1,Unsorted);
        for(int line_index=offset/line_height;line_index*line_height<offset+height;++line_index){
            const size_t row=size_t(line_index)%(info_lines.size()+1);
            if(row<info_lines.size())
                text(w,x,y+line_index*line_height-offset+13,info_lines[row],t.txt,width);
        }
        XSetClipMask(d,gc,None);
    }
    void outline(Window w,int x,int y,int width,int height,unsigned long c) {
        if(width<1||height<1)return;
        XSetForeground(d,gc,c);
        XDrawRectangle(d,w,gc,x,y,unsigned(width-1),unsigned(height-1));
    }
    void button(Window w,int x,int y,int width,int height,const std::string& title,bool highlighted=false) {
        if(width<8||height<8)return;
        fill(w,x,y,width,height,highlighted?t.blue:t.button);
        outline(w,x,y,width,height,highlighted?t.cyan:t.edge);
        const auto label=fit(title,width-6);
        int fw=text_width(label);
        text(w,x+std::max(3,(width-fw)/2),y+height/2+5,label,t.txt,width-6);
    }
    void inset(Window w,int x,int y,int width,int height) {
        fill(w,x,y,width,height,t.glass);
        outline(w,x,y,width,height,t.frame);
    }
    void header(Window w,int width,const std::string& title) {
        fill(w,0,0,width,27,t.head);
        fill(w,12,7,3,14,t.accent);
        line(w,0,26,width-1,26,t.frame);
        text(w,23,19,title,t.bright,width-105);
    }
    void raise_group(Window top) {
        auto now=std::chrono::steady_clock::now();
        if(top==last_raised && now-last_raise<110ms)return;
        last_raise=now;last_raised=top;
        if(top!=main)XRaiseWindow(d,main);
        for(size_t i=0;i<floating_panels.size();++i){
            Window w=floating_panels[i];
            if(w!=top&&!docked[i]&&panel_visible(i))XRaiseWindow(d,w);
        }
        XRaiseWindow(d,top);
    }
    struct Rect {int x,y,w,h;};
    struct FrameExtents {int left=1,right=1,top=1,bottom=1;};
    std::array<FrameExtents,panel_count+1> frame_extents;
    Atom frame_extents_atom=0;

    void refresh_frame_extents(int id,Window w) {
        Atom type=0;int format=0;unsigned long count=0,remaining=0;unsigned char* data=nullptr;
        FrameExtents extents;
        if(XGetWindowProperty(d,w,frame_extents_atom,0,4,False,XA_CARDINAL,
                              &type,&format,&count,&remaining,&data)==Success &&
           type==XA_CARDINAL && format==32 && count==4 && data){
            const auto* values=reinterpret_cast<const unsigned long*>(data);
            extents={int(values[0]),int(values[1]),int(values[2]),int(values[3])};
        }
        if(data)XFree(data);
        frame_extents[size_t(id)]=extents;
    }
    Rect rect_of(int id) const {
        auto [left,right,top,bottom]=frame_extents[size_t(id)];
        if(id==0)return {mx-left,my-top,mw+left+right,mh+top+bottom};
        if(id==1)return {ex-left,ey-top,ew+left+right,eh+top+bottom};
        if(id==2)return {lx-left,ly-top,lw+left+right,lh+top+bottom};
        return {sx-left,sy-top,floating_scopes_width+left+right,scopes_height+top+bottom};
    }

    std::array<std::chrono::steady_clock::time_point,panel_count> dock_after{};
    bool playlist_snap_from_eq=false;
    std::pair<int,int> root_position(Window w,int fallback_x,int fallback_y) const {
        Window child=0;int x=0,y=0;
        if(XTranslateCoordinates(d,w,RootWindow(d,screen),0,0,&x,&y,&child))
            return {x,y};
        return {fallback_x,fallback_y};
    }
    bool panel_visible(size_t panel) const {
        return panel==0?show_eq:panel==1?show_list:show_scopes;
    }
    Window& panel_window(size_t panel) {
        return panel==0?eq_win:panel==1?list_win:scopes_win;
    }
    bool panel_attached(size_t panel) const {return docked[panel]&&panel_visible(panel);}
    bool panels_linked() const {
        return docked[0]&&docked[1]&&(!show_scopes||docked[scopes_panel]);
    }
    int eq_dock_y() const {return mh+(panel_attached(scopes_panel)?scopes_height:0);}
    int left_stack_height() const {return eq_dock_y()+(panel_attached(0)?eh:0);}
    int scopes_width() const {return docked[scopes_panel]?mw:floating_scopes_width;}

    void request_player_size() {
        const auto desired=std::make_pair(player_window_width,player_window_height);
        if(player_resize||desired==observed_player_size)return;
        player_resize=desired;
        player_resize_deadline=std::chrono::steady_clock::now()+300ms;
        XResizeWindow(d,main,desired.first,desired.second);
    }
    bool playlist_on_floating_eq() const {
        return panel_attached(1)&&playlist_with_eq&&!docked[0]&&show_eq;
    }
    int eq_window_height() const {
        return eh+(playlist_on_floating_eq()?floating_playlist_height:0);
    }
    void request_eq_height(){
        const int desired=eq_window_height();
        if(docked[0]||eq_resize_height||desired==observed_eq_height)return;
        eq_resize_height=desired;
        eq_resize_deadline=std::chrono::steady_clock::now()+300ms;
        XSizeHints hints{};
        hints.flags=PMinSize;
        hints.min_width=480;
        hints.min_height=min_eq_height+(playlist_on_floating_eq()?floating_playlist_height:0);
        XSetWMNormalHints(d,floating_panels[0],&hints);
        XResizeWindow(d,floating_panels[0],floating_eq_width,desired);
    }
    void layout_panels(bool resize_player) {
        const bool eq_attached=panel_attached(0),list_attached=panel_attached(1);
        const bool on_eq=playlist_on_floating_eq();
        const bool playlist_right=list_attached&&!playlist_below_eq;
        const bool playlist_below=list_attached&&playlist_below_eq&&!on_eq;
        const int eq_top=eq_dock_y();
        const int left_height=left_stack_height();
        if(resize_player){
            const int width=mw+(playlist_right?floating_playlist_width:0);
            const int height=playlist_right?std::max(left_height,floating_playlist_height):
                left_height+(playlist_below?floating_playlist_height:0);
            XSizeHints hints{};
            hints.flags=PMinSize;
            hints.min_width=480+(playlist_right?floating_playlist_width:0);
            hints.min_height=185+left_height-mh+(playlist_below?floating_playlist_height:0);
            XSetWMNormalHints(d,main,&hints);
            player_window_width=width;
            player_window_height=height;
            request_player_size();
        }
        if(list_attached){
            const Window destination=on_eq?floating_panels[0]:main;
            if(playlist_parent!=destination){
                XReparentWindow(d,embedded_panels[1],destination,0,0);
                playlist_parent=destination;
            }
        }
        if(resize_player)request_eq_height();
        if(panel_attached(scopes_panel))
            XMoveResizeWindow(d,embedded_panels[scopes_panel],0,mh,mw,scopes_height);
        if(eq_attached){
            ew=mw;
            XMoveResizeWindow(d,embedded_panels[0],0,eq_top,ew,eh);
        }
        if(playlist_right){
            lw=floating_playlist_width;
            lh=player_window_height;
            XMoveResizeWindow(d,embedded_panels[1],mw,0,lw,lh);
        } else if(playlist_below||on_eq){
            lw=on_eq?ew:mw;
            lh=floating_playlist_height;
            XMoveResizeWindow(d,embedded_panels[1],0,on_eq?eh:left_height,lw,lh);
        }
    }
    void set_docked(size_t panel,bool attach,bool relayout=true) {
        if(docked[panel]==attach)return;
        Window& active=panel_window(panel);
        if(panel_resize&&panel_resize->panel==panel)panel_resize.reset();
        XUnmapWindow(d,active);
        if(keyboard_panel==active)keyboard_panel=0;
        docked[panel]=attach;
        dock_after[panel]={};
        floating_ready[panel]=false;
        if(panel==scopes_panel)scopes_mapped=false;
        active=attach?embedded_panels[panel]:floating_panels[panel];
        if(!attach){
            if(panel==0)ew=floating_eq_width;
            else if(panel==scopes_panel)XResizeWindow(d,active,floating_scopes_width,scopes_height);
            else {
                lw=floating_playlist_width;
                lh=floating_playlist_height;
                playlist_below_eq=playlist_with_eq=false;
            }
        }
        if(relayout)layout_panels(true);
        if(panel_visible(panel))XMapWindow(d,active);
    }
    void set_panel_visible(size_t panel,bool visible) {
        (panel==0?show_eq:panel==1?show_list:show_scopes)=visible;
        Window window=panel_window(panel);
        if(visible)XMapRaised(d,window);
        else {
            if(panel_resize&&panel_resize->panel==panel)panel_resize.reset();
            XUnmapWindow(d,window);
            if(keyboard_panel==window)keyboard_panel=0;
            if(panel==scopes_panel){
                scopes_mapped=false;
                scope_stream.stop();
            }
            floating_ready[panel]=false;
            dock_after[panel]={};
        }
        layout_panels(true);
    }
    void detect_dock(size_t panel,bool floating_eq_only=false) {
        if(!panel_visible(panel)||!floating_ready[panel]||docked[panel])return;
        int tolerance=16;
        const char* dpi=XGetDefault(d,"Xft","dpi");
        if(dpi){
            try {
                const double scaled=std::stod(dpi)/96*16;
                if(std::isfinite(scaled))tolerance=int(std::clamp(scaled,12.,38.));
            } catch(...) {}
        }
        const Rect peer=rect_of(int(panel)+1);
        const Rect frame=rect_of(0);
        if(panel!=1){
            // Dropping either stacked panel on the visible group's lower edge
            // inserts it into its slot, including when the other panel is docked.
            const int slot=my+(panel==scopes_panel?mh:eq_dock_y());
            const int overlap=std::min(mx+mw,peer.x+peer.w)-std::max(mx,peer.x);
            const auto near=[&](int edge){return std::abs(edge-peer.y)<=tolerance;};
            const bool below_stack=near(my+left_stack_height())||
                near(my+player_window_height+frame_extents[0].bottom);
            const bool above_eq=panel==scopes_panel&&panel_attached(0)&&
                std::abs(slot-(peer.y+peer.h))<=tolerance;
            if(overlap>=std::min(mw,peer.w)/3&&(near(slot)||below_stack||above_eq))
                set_docked(panel,true);
        } else {
            const bool stacked_eq=panel_attached(0);
            const int bottom=my+left_stack_height()+frame_extents[0].bottom;
            const int overlap=std::min(bottom,peer.y+peer.h)-std::max(frame.y,peer.y);
            if(!floating_eq_only&&overlap>=std::min(bottom-frame.y,peer.h)/3&&
               std::abs(mx+mw+frame_extents[0].right-peer.x)<=tolerance){
                playlist_below_eq=playlist_with_eq=false;
                set_docked(panel,true);
                return;
            }
            const auto near_bottom=[&](const Rect& base){
                const int horizontal=std::min(base.x+base.w,peer.x+peer.w)-std::max(base.x,peer.x);
                return horizontal>=std::min(base.w,peer.w)/3&&
                       std::abs(base.y+base.h-peer.y)<=tolerance;
            };
            if(show_eq&&!docked[0]&&floating_ready[0]&&near_bottom(rect_of(1))){
                playlist_below_eq=playlist_with_eq=true;
                set_docked(panel,true);
            } else if(!floating_eq_only&&near_bottom({frame.x,frame.y,frame.w,bottom-frame.y})){
                playlist_below_eq=true;
                playlist_with_eq=stacked_eq;
                set_docked(panel,true);
            }
        }
    }
    void update_eq_size(){
        XWindowAttributes geometry{};
        if(!XGetWindowAttributes(d,floating_panels[0],&geometry))return;
        const int height=geometry.height;
        if(height==observed_eq_height&&
           (!eq_resize_height||std::chrono::steady_clock::now()<eq_resize_deadline))return;
        observed_eq_height=height;
        const int desired=eq_window_height();
        const auto requested=std::exchange(eq_resize_height,std::nullopt);
        if(docked[0])return;
        if(requested&&*requested!=desired){
            request_eq_height();
        } else if(height!=desired){
            eh=std::max(min_eq_height,height-(playlist_on_floating_eq()?floating_playlist_height:0));
            layout_panels(false);
        }
    }
    void update_player_size() {
        // The manager may report stacking at the old size while our resize
        // is still in flight. Keep that separate from a resize by the user.
        XWindowAttributes geometry{};
        if(!XGetWindowAttributes(d,main,&geometry))return;
        const auto current=std::make_pair(geometry.width,geometry.height);
        if(current==observed_player_size &&
           (!player_resize||std::chrono::steady_clock::now()<player_resize_deadline))return;
        observed_player_size=current;
        const auto desired=std::make_pair(player_window_width,player_window_height);
        if(player_resize && *player_resize!=desired){
            player_resize.reset();
            request_player_size();
            return;
        }
        player_resize.reset();
        if(current==desired)return;
        mw=std::max(480,mw+current.first-desired.first);
        mh=std::max(185,mh+current.second-desired.second);
        player_window_width=current.first;
        player_window_height=current.second;
        layout_panels(false);
    }
    void configure_window(const XConfigureEvent& event) {
        const auto settle=std::chrono::steady_clock::now()+140ms;
        if(event.window==main){
            auto [nx,ny]=root_position(main,mx,my);
            if(nx!=mx||ny!=my){
                mx=nx;my=ny;
                for(size_t i=0;i<docked.size();++i)
                    if(!docked[i]&&floating_ready[i])dock_after[i]=settle;
                if(!docked[1]&&floating_ready[1])playlist_snap_from_eq=false;
            }
            if(std::make_pair(event.width,event.height)!=observed_player_size)
                update_player_size();
            return;
        }
        for(size_t i=0;i<floating_panels.size();++i){
            if(event.window!=floating_panels[i])continue;
            if(i==0&&event.height!=observed_eq_height)update_eq_size();
            if(docked[i])continue;
            int& x=i==0?ex:i==1?lx:sx;
            int& y=i==0?ey:i==1?ly:sy;
            auto [nx,ny]=root_position(event.window,x,y);
            if(nx!=x||ny!=y){
                x=nx;y=ny;
                if(floating_ready[i]){
                    dock_after[i]=settle;
                    if(i==1)playlist_snap_from_eq=false;
                    else if(i==0&&!docked[1]&&floating_ready[1]&&
                            (dock_after[1]==Clock::time_point{}||playlist_snap_from_eq)){
                        dock_after[1]=settle;
                        playlist_snap_from_eq=true;
                    }
                }
            }
            if(i==0){
                if(ew!=event.width){
                    ew=floating_eq_width=event.width;
                    if(playlist_on_floating_eq())layout_panels(false);
                }
            }
            else if(i==1){lw=floating_playlist_width=event.width;lh=floating_playlist_height=event.height;}
            else {
                floating_scopes_width=event.width;
                scopes_height=std::max(min_scopes_height,event.height);
            }
        }
    }
    void panel_mapped(Window window) {
        for(size_t i=0;i<floating_panels.size();++i){
            if(window!=floating_panels[i]||docked[i]||!panel_visible(i))continue;
            floating_ready[i]=true;
        }
    }
    void init_dnd() {
        auto atom=[this](const char* s){return XInternAtom(d,s,False);};
        xdnd_aware=atom("XdndAware");xdnd_enter=atom("XdndEnter");
        xdnd_position=atom("XdndPosition");xdnd_status=atom("XdndStatus");
        xdnd_drop=atom("XdndDrop");xdnd_leave=atom("XdndLeave");
        xdnd_finished=atom("XdndFinished");xdnd_selection=atom("XdndSelection");
        xdnd_action_copy=atom("XdndActionCopy");xdnd_type_list=atom("XdndTypeList");
        uri_list=atom("text/uri-list");plain_text=atom("text/plain;charset=utf-8");
        drop_property=atom("CHINAMP_DND_DATA");incr=atom("INCR");
        long version=5;
        const auto advertise=[&](Window window){
            XChangeProperty(d,window,xdnd_aware,XA_ATOM,32,PropModeReplace,
                            reinterpret_cast<unsigned char*>(&version),1);
        };
        advertise(main);
        for(Window w:floating_panels)advertise(w);
        for(Window w:embedded_panels)advertise(w);
    }
    void reply_dnd(Window destination,Atom kind,bool success) {
        if(!drop_source)return;
        XEvent reply{};
        reply.xclient.type=ClientMessage;reply.xclient.display=d;
        reply.xclient.window=drop_source;reply.xclient.message_type=kind;
        reply.xclient.format=32;
        reply.xclient.data.l[0]=long(destination);
        reply.xclient.data.l[1]=success?1:0;
        if(kind==xdnd_status) reply.xclient.data.l[4]=success?long(xdnd_action_copy):0;
        if(kind==xdnd_finished)reply.xclient.data.l[2]=success?long(xdnd_action_copy):0;
        XSendEvent(d,drop_source,False,NoEventMask,&reply);
        XFlush(d);
    }
    void clear_drop(){
        drop_hover=drop_plays=false;drop_source=0;drop_target=0;drop_type=0;
        drop_incr=false;drop_deadline={};drop_buffer.clear();
    }
    void finish_drop(bool ok) {
        reply_dnd(drop_target,xdnd_finished,ok);
        clear_drop();
    }
    bool do_drop(const std::string& data) {
        const size_t old=playlist.files.size();
        std::stringstream ss(data);std::string line;
        while(std::getline(ss,line)) {
            line=trim(line);
            if(line.empty()||line[0]=='#')continue;
            auto path=drop_path(line);
            if(path)playlist.add_file(*path);
        }
        if(playlist.files.size()==old)return false;
        note="Files added";
        if(drop_plays){
            const auto first=playlist.files.begin()+old;
            const auto playable=std::find_if(first,playlist.files.end(),[this](const auto& file){
                return engine.has_module_support()||!module_file(file);
            });
            playlist.selected=playable==playlist.files.end()?old:size_t(playable-playlist.files.begin());
            if(start_selected(0.))return true;
        }
        engine.set_order(playlist.files,shuffle);
        return true;
    }
    void on_selection(const XSelectionEvent& event) {
        if(drop_deadline==Clock::time_point{}||event.selection!=xdnd_selection||
           event.requestor!=drop_target||event.target!=drop_type)return;
        if(event.property!=drop_property){finish_drop(false);return;}
        Atom actual=0;int format=0;unsigned long count=0,remaining=0;
        unsigned char* data=nullptr;
        const int result=XGetWindowProperty(d,drop_target,drop_property,0,max_drop_bytes/4,True,
                AnyPropertyType,&actual,&format,&count,&remaining,&data);
        if(result==Success&&actual==incr&&format==32&&count==1&&remaining==0&&data&&
           *reinterpret_cast<const unsigned long*>(data)<=max_drop_bytes){
            XFree(data);
            drop_incr=true;drop_buffer.clear();return;
        }
        const bool accepted=result==Success&&actual==drop_type&&format==8&&remaining==0&&
            count<=max_drop_bytes&&data&&count>0&&
            do_drop(std::string(reinterpret_cast<const char*>(data),count));
        if(data)XFree(data);
        finish_drop(accepted);
    }
    void on_property(const XPropertyEvent& event) {
        if(event.atom==frame_extents_atom){
            if(event.window==main)refresh_frame_extents(0,main);
            else {
                const auto panel=std::find(floating_panels.begin(),floating_panels.end(),event.window);
                if(panel!=floating_panels.end())
                    refresh_frame_extents(int(panel-floating_panels.begin())+1,event.window);
            }
            return;
        }
        if(!drop_incr||event.window!=drop_target||event.atom!=drop_property||
           event.state!=PropertyNewValue)return;
        Atom type=0;int format=0;unsigned long count=0,remaining=0;
        unsigned char* data=nullptr;
        int rc=XGetWindowProperty(d,drop_target,drop_property,0,4*1024*1024,True,
                AnyPropertyType,&type,&format,&count,&remaining,&data);
        if(rc!=Success||format!=8||remaining>0||drop_buffer.size()+count>16*1024*1024){
            if(data)XFree(data);
            finish_drop(false);
            return;
        }
        if(count==0)finish_drop(do_drop(drop_buffer));
        else drop_buffer.append(reinterpret_cast<char*>(data),count);
        if(data)XFree(data);
    }
    void on_dnd(const XClientMessageEvent& event) {
        if(event.format!=32||event.data.l[0]==0)return;
        if(event.message_type==xdnd_enter) {
            if(event.window!=main&&event.window!=eq_win&&event.window!=list_win&&event.window!=scopes_win)return;
            if(drop_deadline!=Clock::time_point{})finish_drop(false);
            else clear_drop();
            drop_source=Window(event.data.l[0]);drop_target=event.window;
            std::vector<Atom> offered;
            if(event.data.l[1]&1) {
                Atom ty;int format;unsigned long count,remaining;unsigned char* mem=nullptr;
                if(XGetWindowProperty(d,drop_source,xdnd_type_list,0,1024,False,XA_ATOM,
                      &ty,&format,&count,&remaining,&mem)==Success && mem) {
                    auto* a=reinterpret_cast<Atom*>(mem);
                    if(ty==XA_ATOM&&format==32&&remaining==0)offered.assign(a,a+count);
                    XFree(mem);
                }
            } else for(int i=2;i<=4;i++)
                if(event.data.l[i])offered.push_back(Atom(event.data.l[i]));
            for(Atom a:offered)if(a==uri_list)drop_type=uri_list;
            if(!drop_type)for(Atom a:offered)if(a==plain_text)drop_type=plain_text;
            drop_hover=(drop_type!=0);
        } else if(Window(event.data.l[0])!=drop_source||event.window!=drop_target){
            return;
        } else if(event.message_type==xdnd_position) {
            if(drop_deadline!=Clock::time_point{})return;
            // Some file managers address drops on docked child panels to the
            // native player window. Use the pointer's root position in that case.
            const uint32_t position=uint32_t(event.data.l[2]);
            const int x=int16_t(position>>16)-mx,y=int16_t(position&0xffff)-my;
            drop_plays=drop_target==main&&x>=0&&x<mw&&y>=0&&y<mh;
            reply_dnd(event.window,xdnd_status,drop_type!=0);
        } else if(event.message_type==xdnd_leave) {
            clear_drop();
        } else if(event.message_type==xdnd_drop) {
            if(drop_deadline!=Clock::time_point{})return;
            if(!drop_type){finish_drop(false);return;}
            drop_deadline=Clock::now()+8s;
            Time when=Time(event.data.l[2]);
            XConvertSelection(d,xdnd_selection,drop_type,drop_property,
                              event.window,when?when:CurrentTime);
        }
    }
    static std::string stamp(double seconds) {
        if(!std::isfinite(seconds)||seconds<0)seconds=0;
        const auto n=uint64_t(std::min(seconds,3155760000.));
        char s[64];
        if(n>=3600)std::snprintf(s,sizeof s,"%llu:%02llu:%02llu",
            (unsigned long long)(n/3600),(unsigned long long)((n/60)%60),(unsigned long long)(n%60));
        else std::snprintf(s,sizeof s,"%llu:%02llu",
            (unsigned long long)(n/60),(unsigned long long)(n%60));
        return s;
    }
    void draw_audio_visualizer(Window w,int viz_left,int viz_top,int viz_w,int viz_h) {
        for(int y=viz_top+7;y<viz_top+viz_h-4;y+=11)
            line(w,viz_left+4,y,viz_left+viz_w-4,y,t.low);
        auto samples=engine.sample_snapshot();
        auto bars=spectrum(samples);
        for(int i=0;i<24;i++) {
            float val=std::clamp(bars[i],0.f,1.f);
            level[i]=val>level[i] ? (val*.82f+level[i]*.18f) :
                                    (val*.17f+level[i]*.83f);
            peak[i]=std::max(level[i],peak[i]-.028f);
        }
        if(visual_mode==VIS_SCOPE) {
            int mid=viz_top+viz_h/2,last=mid;
            line(w,viz_left+4,mid,viz_left+viz_w-4,mid,t.dim);
            for(int x=0;x<viz_w-8;x++){
                size_t i=std::min(size_t(FFT_N-1),size_t(x)*FFT_N/size_t(viz_w-8));
                int y=std::clamp(mid-int(samples[i]*30),viz_top+5,viz_top+viz_h-5);
                if(x)line(w,viz_left+x+3,last,viz_left+x+4,y,t.green);
                last=y;
            }
        } else if(visual_mode==VIS_SPECTROGRAM) {
            const auto now=std::chrono::steady_clock::now();
            if(now-last_spectrogram_tick>=65ms){
                spectrogram[spectrogram_pos]=bars;
                spectrogram_pos=(spectrogram_pos+1)%spectrogram.size();
                last_spectrogram_tick=now;
            }
            int usable_h=viz_h-10;
            for(int x=0;x<viz_w-8;x++){
                size_t col=(spectrogram_pos + x*spectrogram.size()/size_t(std::max(1,viz_w-8)))%spectrogram.size();
                for(int b=0;b<24;b++){
                    // Retain logarithmic-frequency bins. Only colour
                    // intensity changes: quiet signals fall below the floor.
                    // Spectral tilt compensates for 1/f music energy: vocals
                    // and treble don't vanish under bass-dominated tracks.
                    float tilt=0.26f*float(b)/23.f;
                    float val=std::clamp((spectrogram[col][b]+tilt-0.27f)/0.53f,0.f,1.f);
                    val=std::pow(val,1.05f);
                    int bh=std::max(1,usable_h/24);
                    int y=viz_top+viz_h-5-(b+1)*bh;
                    unsigned long colour = val<0.30f ? blend_rgb(t.glass,t.green,val/0.30f) :
                        val<0.70f ? blend_rgb(t.green,t.amber,(val-0.30f)/0.40f) :
                                    blend_rgb(t.amber,t.red,(val-0.70f)/0.30f);
                    fill(w,viz_left+4+x,y,1,std::max(1,bh-1),colour);
                }
            }
        } else if(visual_mode==VIS_VU) {
            // Two simple analogue-style VU meters.
            for(int mtr=0;mtr<2;mtr++){
                int cx=viz_left + viz_w/4 + mtr*(viz_w/2);
                int cy=viz_top + viz_h - 10;
                for(int step=0;step<=10;step++){
                    double ang=(160-step*12)*PI/180.0;
                    int x1=int(cx+std::cos(ang)*18), y1=int(cy-std::sin(ang)*18);
                    int x2=int(cx+std::cos(ang)*24), y2=int(cy-std::sin(ang)*24);
                    line(w,x1,y1,x2,y2,step<7?t.green:(step<9?t.amber:t.red));
                }
                fill(w,cx-2,cy-2,5,5,t.metal);
                double nang=(160-120*vu_level[mtr])*PI/180.0;
                int nx=int(cx+std::cos(nang)*22), ny=int(cy-std::sin(nang)*22);
                line(w,cx,cy,nx,ny,t.cyan);
                text(w,cx-12,cy-28,mtr==0?"L":"R",t.dim,24);
            }
        } else if(visual_mode==VIS_PHASE){
            int cx=viz_left+viz_w/2,cy=viz_top+viz_h/2;
            line(w,cx,viz_top+5,cx,viz_top+viz_h-5,t.low);
            line(w,viz_left+5,cy,viz_left+viz_w-5,cy,t.low);
            auto stereo=engine.stereo_snapshot();
            float max_amp=0.f;
            for(const auto& sample:stereo){
                max_amp=std::max({max_amp,std::abs(sample.first),
                                 std::abs(sample.second)});
            }
            float phase_gain=std::min(12.f,0.85f/std::max(0.06f,max_amp));
            std::array<XPoint,FFT_N/4> pts{};
            for(size_t i=0;i<pts.size();i++){
                auto [l,r]=stereo[i*4];
                float mid=std::clamp((l+r)*phase_gain*.5f,-1.f,1.f);
                float side=std::clamp((l-r)*phase_gain*.5f,-1.f,1.f);
                pts[i].x=short(cx+int(side*(viz_w/2-8)));
                pts[i].y=short(cy-int(mid*(viz_h/2-7)));
            }
            XSetForeground(d,gc,t.green);
            XDrawPoints(d,w,gc,pts.data(),int(pts.size()),CoordModeOrigin);
        } else {
            int bw=std::max(3,(viz_w-12)/24-1);
            for(int i=0;i<24;i++) {
                int pieces=std::clamp(int(level[i]*13),0,13);
                int base_x=viz_left+6+i*((viz_w-12)/24);
                for(int p=0;p<pieces;p++){
                    int yy=viz_top+viz_h-6-p*4;
                    unsigned long c=p<8?t.green:(p<11?t.amber:t.red);
                    fill(w,base_x,yy,bw,3,c);
                }
                int py=viz_top+viz_h-6-int(peak[i]*13)*4;
                fill(w,base_x,py,bw,2,t.cyan);
            }
        }
    }
    void draw_main(Window w) {
        fill(w,0,0,mw,mh,t.bg);
        header(w,mw,"chinAMP / Player");
        const bool linked=panels_linked();
        button(w,mw-217,3,140,20,
               "@"+std::to_string(engine.output_rate()/1000)+" kHz",
               engine.output_rate()!=STANDARD_RATE);
        button(w,mw-69,3,62,20,linked?"Free":"Link",linked);
        size_t shown=(engine.active()||engine.ended())&&playing_index<playlist.files.size()
            ?playing_index:playlist.selected;
        std::string track=playlist.files.empty()?"Add music from the playlist":
            basename(playlist.files[std::min(shown,playlist.files.size()-1)]);
        inset(w,13,34,mw-26,27);
        scroll_text(w,22,53,drop_hover&&drop_plays?"Release to play":track,t.txt,mw-44);

        auto meters=engine.meter_snapshot();
        if(!engine.active()||engine.is_paused())meters={0.f,0.f};
        for(int i=0;i<2;i++){
            // dBFS display, -48 dB -> zero, 0 dB -> full. Linear
            // amplitude was barely visible on normal mastered music.
            float v=std::clamp(float((20*std::log10(
                std::max(1e-6f,meters[size_t(i)]))+48.0)/48.0),0.f,1.f);
            vu_level[i]=v>vu_level[i]?v*.75f+vu_level[i]*.25f:
                         v*.20f+vu_level[i]*.80f;
            if(vu_level[i]>=vu_peak[i]){
                vu_peak[i]=vu_level[i];vu_hold[size_t(i)]=28;
            } else if(vu_hold[size_t(i)]>0)--vu_hold[size_t(i)];
            else vu_peak[i]=std::max(vu_level[i],vu_peak[i]-0.012f);
        }

        int meter_w=28;
        int viz_left=13,viz_top=67,viz_h=64;
        int viz_w=std::max(180,mw-272-meter_w);
        inset(w,viz_left,viz_top,viz_w,viz_h);
        if(visual_mode==VIS_INFO)draw_info(w,viz_left+8,viz_top+20,viz_w-16,viz_h-23);
        else draw_audio_visualizer(w,viz_left,viz_top,viz_w,viz_h);

        const char* vis_name = visual_mode==VIS_SCOPE ? "Scope" :
                               visual_mode==VIS_SPECTROGRAM ? "Spectrogram" :
                               visual_mode==VIS_VU ? "VU" :
                               visual_mode==VIS_PHASE ? "Stereo phase" :
                               visual_mode==VIS_INFO ? "Info" : "Spectrum";
        text(w,viz_left+8,viz_top+16,vis_name,t.dim,viz_w-16);

        const int rx=viz_left+viz_w+13;
        const int vu_x=mw-meter_w-13;
        inset(w,rx,viz_top,vu_x-rx-5,36);
        scroll_text(w,rx+7,viz_top+16,stamp(engine.position())+" / "+stamp(engine.track_duration.load()),
             t.green,vu_x-rx-16);
        const bool show_warning=Clock::now()<output_warning_until;
        scroll_text(w,rx+7,viz_top+31,show_warning?output_warning:current_meta.caption,
                    show_warning?t.yellow:t.dim,vu_x-rx-16);
        text(w,rx+3,119,"Vol.",t.dim,40);
        const int volx=rx+44,volw=vu_x-volx-5;
        inset(w,volx,108,volw,15);
        fill(w,volx+3,111,(volw-6)*engine.volume.load()/100,9,t.green);

        // Always-on stereo peak-hold meters on the right.
        inset(w,vu_x,viz_top,meter_w,56);
        for(int ch=0;ch<2;ch++){
            int bx=vu_x+5+ch*10;
            fill(w,bx,viz_top+5,7,46,t.slot);
            int lit=std::clamp(int(vu_level[ch]*11),0,11);
            for(int s=0;s<lit;s++){
                int yy=viz_top+47-s*4;
                unsigned long c=s<7?t.green:(s<9?t.amber:t.red);
                fill(w,bx,yy,7,3,c);
            }
            int py=viz_top+47-int(vu_peak[ch]*11)*4;
            fill(w,bx-1,py,9,2,t.cyan);
        }
        text(w,vu_x+5,viz_top+64,"L",t.dim,10);
        text(w,vu_x+15,viz_top+64,"R",t.dim,10);

        for(size_t i=0;i<panel_count;++i)
            button(w,mw-toggle_offsets[i],panel_toggle_y,toggle_widths[i],panel_toggle_height,
                   toggle_labels[i],panel_visible(toggle_panels[i]));
        inset(w,13,142,mw-26,12);
        double dur=engine.track_duration.load();
        if(dur>0){
            int progress=int((mw-32)*std::clamp(engine.position()/dur,0.,1.));
            fill(w,16,145,progress,6,t.green);
            fill(w,std::clamp(16+progress,16,mw-22),143,5,10,t.metal);
        }
        const int buttonw=(mw-26-82-30)/5;
        int x=13;
        const std::array<std::string,5> transport={"Prev","Play","Pause","Stop","Next"};
        for(size_t i=0;i<transport.size();++i){
            const bool active=engine.active() && (engine.is_paused() ? i==2 : i==1);
            button(w,x,156,buttonw,28,transport[i],active);
            x+=buttonw+6;
        }
        button(w,x,156,82,28,"Shuffle",shuffle);
    }
    // Leave one pixel between the slider thumb and the outer track border.
    static constexpr int adjustment_inset=4;
    static constexpr int adjustment_travel(int width) {return width-2*adjustment_inset-1;}
    static int adjustment_value(int mouse_x,int x,int width) {
        return std::clamp(int(std::lround((mouse_x-x-adjustment_inset)*30.0/
                                          adjustment_travel(width)))-15,-15,15);
    }
    void draw_adjustment(Window w,int x,int y,int width,int height,int value,int label_y,
                         bool available=true) {
        const int left=x+adjustment_inset;
        const int travel=adjustment_travel(width);
        inset(w,x,y,width,height);
        fill(w,left,y+height/2-1,travel+1,2,t.metal);
        const int thumb=left+int(std::lround(travel*(value+15)/30.0));
        fill(w,thumb-3,y,7,height,available?t.yellow:t.dim);
        if(available){
            text(w,left,label_y,"-15%",t.dim);
            text(w,left+travel-text_width("+15%"),label_y,"+15%",t.dim);
        } else {
            text(w,x,label_y,"Unavailable",t.dim,width);
        }
    }
    void draw_gain_label(Window w,int x,int y,const char* label) {
        XRectangle ink{0,-9,8,12};
        if(font_set){
            XRectangle logical{};
            Xutf8TextExtents(font_set,label,1,&ink,&logical);
        } else if(font){
            int direction=0,ascent=0,descent=0;
            XCharStruct bounds{};
            XTextExtents(font,label,1,&direction,&ascent,&descent,&bounds);
            ink={bounds.lbearing,short(-bounds.ascent),
                 static_cast<unsigned short>(bounds.rbearing-bounds.lbearing),
                 static_cast<unsigned short>(bounds.ascent+bounds.descent)};
        }
        text(w,x-ink.x-ink.width/2,y-ink.y-ink.height/2,label,t.dim);
    }
    void draw_resize_grip(Window w,int width,int height) {
        fill(w,width/2-22,height-5,44,2,t.accent);
    }
    bool begin_panel_resize(const XButtonEvent& button) {
        if(button.button!=Button1)return false;
        const bool scopes=button.window==embedded_panels[scopes_panel];
        if(!scopes&&button.window!=embedded_panels[0])return false;
        const size_t panel=scopes?scopes_panel:0;
        const int height=scopes?scopes_height:eh;
        if(!panel_attached(panel)||button.y<height-resize_grip_height||button.y>=height)return false;
        panel_resize=PanelResize{panel,height,button.y_root};
        return true;
    }
    void resize_docked_panel(int root_y) {
        const bool scopes=panel_resize->panel==scopes_panel;
        int& height=scopes?scopes_height:eh;
        const int next=std::clamp(panel_resize->height+root_y-panel_resize->root_y,
                                  scopes?min_scopes_height:min_eq_height,2160);
        if(height==next)return;
        height=next;
        layout_panels(true);
    }
    void draw_eq(Window w){
        fill(w,0,0,ew,eh,t.bg);
        header(w,ew,"chinAMP  /  Equalizer");
        if(docked[0])button(w,ew-69,3,62,20,"Float");
        button(w,11,34,64,24,engine.eq_on.load()?"EQ on":"EQ off",engine.eq_on.load());
        button(w,80,34,65,24,"Flat");
        button(w,150,34,65,24,"Bass");
        button(w,220,34,65,24,"Vocal");
        // Tempo-preserving pitch shift uses FFmpeg's Rubber Band filter.
        text(w,301,42,"Pitch",t.dim,53);
        const int px=355,pw=std::max(80,ew-px-17);
        const int shown=dragging_pitch?pitch_preview:engine.pitch();
        draw_adjustment(w,px,37,pw,12,shown,61,engine.has_pitch_support());
        text(w,301,56,(shown>=0?"+":"")+std::to_string(shown)+"%",t.green,53);
        button(w,11,65,110,23,engine.has_vinyl_support()?
            (engine.vinyl()?"Vinyl on":"Vinyl off"):"No vinyl",engine.vinyl());
        text(w,131,82,"Deck speed",t.dim,100);
        const int sx=287,sw=std::max(80,ew-sx-17);
        const int speed=dragging_speed?speed_preview:engine.speed();
        draw_adjustment(w,sx,69,sw,14,speed,98);
        text(w,232,82,(speed>0?"+":"")+std::to_string(speed)+"%",t.green,50);
        inset(w,12,104,ew-24,eh-114);
        const int top=eq_slider_top,bottom=eh-33,range=bottom-top;
        const int left=47,step=(ew-91)/10;
        for(int j=0;j<11;j++){
            int x=left+j*step;
            fill(w,x-3,top,7,range,t.slot);
            fill(w,x-1,top,3,range,t.edge);
            line(w,x-8,top+range/2,x+9,top+range/2,t.dim);
            int value=engine.eq[j].load();
            int y=top+(12-value)*range/24;
            fill(w,x-9,y-7,19,15,t.shadow);
            fill(w,x-8,y-6,17,13,engine.eq_on.load()?t.accent:t.dim);
            fill(w,x-5,y,11,1,t.bright);
            char label[20]{};
            if(j==0)std::snprintf(label,sizeof label,"Pre");
            else if(FREQ[j-1]<1000)std::snprintf(label,sizeof label,"%d",int(FREQ[j-1]));
            else std::snprintf(label,sizeof label,"%dk",int(FREQ[j-1]/1000));
            text(w,x-12,eh-13,label,t.txt,38);
        }
        draw_gain_label(w,23,top,"+");
        draw_gain_label(w,23,top+range/2,"0");
        draw_gain_label(w,23,bottom,"-");
        if(docked[0])draw_resize_grip(w,ew,eh);
    }
    size_t visible() const{return size_t(std::max(1,(lh-152)/20));}
    void draw_list(Window w) {
        fill(w,0,0,lw,lh,t.bg);
        header(w,lw,"chinAMP  /  Playlist");
        if(docked[1])button(w,lw-69,3,62,20,"Float");
        size_t show=visible();
        playlist.top=std::min(playlist.top,playlist.files.size()>show?playlist.files.size()-show:0);
        inset(w,11,32,lw-22,lh-151);
        size_t stop=std::min(playlist.files.size(),playlist.top+show);
        for(size_t i=playlist.top;i<stop;i++){
            int row=int(i-playlist.top),y=36+row*20;
            if(i==playlist.selected)fill(w,15,y-2,lw-44,19,t.blue);
            else if(row%2)fill(w,15,y-2,lw-44,19,t.low);
            const bool playing=engine.active()&&i==playing_index;
            const bool heard=played_files.count(playlist.files[i])!=0;
            const std::string marker=playing?"> ":heard?". Played: ":". ";
            scroll_text(w,20,y+12,std::to_string(i+1)+marker+basename(playlist.files[i]),
                        playing?t.cyan:heard?t.dim:t.txt,lw-56);
        }
        if(playlist.files.empty()){
            const int bottom=lh-119;
            const int first_line=std::min(92,bottom-10);
            text(w,27,first_line,"Drop music or folders here",t.green,lw-56);
            if(first_line+26<bottom)
                text(w,27,first_line+26,"Or select Add to browse files",t.dim,lw-56);
        }

        int travel=int(show*20);
        fill(w,lw-25,34,11,travel,t.slot);
        if(!playlist.files.empty()){
            double count=double(playlist.files.size());
            int thumb=std::max(16,int(travel*std::min(1.,double(show)/count)));
            thumb=std::min(thumb,travel);
            int offset=count>show?int((travel-thumb)*double(playlist.top)/
                double(playlist.files.size()-show)):0;
            fill(w,lw-24,35+offset,9,thumb-2,t.accent);
        }
        const int gap=5,bw=(lw-24-4*gap)/5;
        int x_loop=12;
        const bool gap_enabled=engine.playlist_gap.load();
        button(w,lw-139,lh-118,127,23,gap_enabled?"Gap 0.5 s":"Gap off",gap_enabled);
        if(drop_hover&&!drop_plays){
            text(w,15,lh-99,"Release to add tracks",t.yellow,lw-164);
        } else if(loop_a_set||loop_b_set){
            const std::string markers="A "+(loop_a_set?stamp(loop_a):"—")+
                "   B "+(loop_b_set?stamp(loop_b):"—")+(loop_enabled?"   Loop on":"");
            scroll_text(w,15,lh-99,markers,t.dim,lw-164);
        }
        const std::array<std::string,5> loop_buttons={"Set A","Set B","Loop","Find B","WAV"};
        for(size_t i=0;i<loop_buttons.size();i++){
            button(w,x_loop,lh-89,bw,27,loop_buttons[i],i==2&&loop_enabled);
            x_loop+=bw+gap;
        }
        int foot=lh-55;
        int x=12;
        for(const auto& title:{std::string("Add"),std::string("Remove"),std::string("Clear"),
                              std::string("Shuffle"),std::string("Save")}){
            button(w,x,foot,bw,27,title);x+=bw+gap;
        }
        scroll_text(w,15,lh-10,std::to_string(playlist.files.size())+" tracks  |  "+note,
             t.dim,lw-30);
    }
    void draw_channel_scopes(Window w,int count) {
        const int width=scopes_width(),height=scopes_height;
        fill(w,0,0,width,height,t.bg);
        header(w,width,"chinAMP / Channel scopes");
        if(docked[scopes_panel]){
            button(w,width-69,3,62,20,"Float");
            draw_resize_grip(w,width,height);
        }
        if(!count){
            const char* label="Play a track to see its channels";
            if(engine.active())label=scope_stream.note_channels()==0?"No channels with notes":"Waiting for channels";
            text(w,16,65,label,t.txt,width-32);
            return;
        }
        const auto grid=choose_scope_grid(count);
        const int cell_width=(width-16)/grid.columns;
        const int row_height=(height-56)/grid.rows;
        const int cell_height=row_height-(row_height<18?2:4);
        const auto next=scope_stream.write_position();
        for(int ch=0;ch<grid.rows*grid.columns;++ch){
            const int x=8+(ch%grid.columns)*cell_width;
            const int y=33+(ch/grid.columns)*row_height;
            if(ch>=count){
                outline(w,x,y,cell_width-6,cell_height,t.slot);
                continue;
            }
            inset(w,x,y,cell_width-6,cell_height);
            const int half=(cell_height-3)/2;
            const int mid=y+cell_height/2;
            const int wave_width=cell_width-20;
            line(w,x+7,mid,x+7+wave_width,mid,t.frame);
            std::array<XPoint,ScopeStream::points> wave{};
            const auto& values=scope_stream.samples[size_t(ch)];
            for(size_t i=0;i<wave.size();++i){
                const auto v=values[(next+i)%values.size()];
                wave[i]={short(x+7+int(i)*wave_width/int(wave.size()-1)),short(mid-std::lround(v*half))};
            }
            XSetForeground(d,gc,t.cyan);
            XDrawLines(d,w,gc,wave.data(),int(wave.size()),CoordModeOrigin);
        }
        const int available=scope_stream.note_channels().value_or(current_meta.channels);
        std::string label=std::to_string(count)+(count==1?" channel":" channels");
        if(scope_stream.failed)label="Scopes unavailable";
        else if(count<available)label="Showing "+std::to_string(count)+" of "+std::to_string(available)+" channels";
        text(w,12,height-11,label,t.txt,width-24);
    }
    void update_channel_scopes() {
        if(!engine.active()||current_meta.channels<=0||scope_file.empty()){
            if(scope_stream.started())scope_stream.stop();
            return;
        }
        const auto position=engine.position();
        if(!scope_stream.started())
            scope_stream.start(scope_file,current_meta.channels,position);
        scope_stream.advance(position,engine.is_paused());
    }
    void draw_surface(int idx,Window window,int width,int height) {
        if(width<1||height<1)return;
        if(!buffers[idx]||bufw[idx]!=width||bufh[idx]!=height){
            if(buffers[idx])XFreePixmap(d,buffers[idx]);
            buffers[idx]=XCreatePixmap(d,window,unsigned(width),unsigned(height),
                                      unsigned(DefaultDepth(d,screen)));
            bufw[idx]=width;bufh[idx]=height;
        }
        if(idx==0)draw_main(buffers[idx]);
        else if(idx==1)draw_eq(buffers[idx]);
        else if(idx==2)draw_list(buffers[idx]);
        else draw_channel_scopes(buffers[idx],scope_count());
        const Window active_focus=(focused==main||focused==playlist_parent)&&keyboard_panel?
            keyboard_panel:focused;
        outline(buffers[idx],0,0,width,height,active_focus==window?t.accent:t.frame);
        XCopyArea(d,buffers[idx],window,gc,0,0,unsigned(width),unsigned(height),0,0);
    }
    void redraw(){
        draw_surface(0,main,mw,mh);
        if(show_eq)draw_surface(1,eq_win,ew,eh);
        if(show_list)draw_surface(2,list_win,lw,lh);
        if(show_scopes&&scopes_mapped&&(!docked[scopes_panel]||player_mapped)){
            update_channel_scopes();
            draw_surface(3,scopes_win,scopes_width(),scopes_height);
        }
    }
    void warn_output(std::string message){
        output_warning=std::move(message);
        output_warning_until=Clock::now()+6s;
    }
    bool start_selected(double seek=-1,bool paused=false,bool fallback=true) {
        if(playlist.files.empty())return false;
        playlist.ensure_visible(visible());
        if(module_file(playlist.files[playlist.selected])&&!engine.has_module_support()){
            note="Module playback requires FFmpeg with libopenmpt";
            warn_output("Module playback unavailable");
            return false;
        }
        if(seek<0)seek=resume&&resume->first==playlist.selected?resume->second:0.;
        resume.reset();
        ++loop_revision;
        if(playing_index!=playlist.selected){
            loop_enabled=loop_a_set=loop_b_set=false;
        }
        current_meta={};
        note=paused?"Paused":"Playing";
        playing_index=playlist.selected;
        engine.set_order(playlist.files,shuffle);
        if(engine.start(playing_index,seek,loop_enabled,paused))return true;
        if(fallback&&engine.output_rate()!=STANDARD_RATE){
            const auto unavailable=std::to_string(engine.output_rate()/1000)+" kHz unavailable";
            engine.set_output_rate(STANDARD_RATE);
            if(engine.start(playing_index,seek,loop_enabled,paused)){
                note=unavailable+". Using 48 kHz.";
                warn_output(unavailable);
                return true;
            }
        }
        resume=std::make_pair(playing_index,seek);
        note=engine.backend_error();
        warn_output("Audio output unavailable");
        return false;
    }
    static int next_output_rate(int rate){
        if(rate==STANDARD_RATE)return MID_RATE;
        return rate==MID_RATE?HIGH_RATE:STANDARD_RATE;
    }
    void cycle_output_rate(){
        sync_playback();
        const int previous=engine.output_rate();
        const bool playing=engine.active()&&playing_index<playlist.files.size();
        const bool paused=engine.is_paused();
        const double seek=engine.position();
        const size_t selection=playlist.selected;
        const auto saved_resume=resume;
        if(playing)playlist.selected=playing_index;
        bool accepted=false;
        for(int requested=next_output_rate(previous);requested!=previous;requested=next_output_rate(requested)){
            engine.set_output_rate(requested);
            accepted=playing?start_selected(seek,paused,false):engine.test_output();
            if(accepted){
                output_warning_until={};
                note="Output: "+std::to_string(requested/1000)+" kHz";
                break;
            }
        }
        if(!accepted){
            engine.set_output_rate(previous);
            const bool recovered=!playing||start_selected(seek,paused,false);
            if(recovered){
                note="Other output rates unavailable. Kept "+std::to_string(previous/1000)+" kHz.";
                warn_output("Other rates unavailable");
            }
        }
        if(!playing)resume=saved_resume;
        playlist.selected=selection;
        playlist.ensure_visible(visible());
    }
    void sync_playback(){
        std::vector<std::string> heard;
        const auto track=engine.take_track_change(heard);
        for(auto& song:heard)played_files.insert(std::move(song));
        if(!track)return;
        size_t index=track->index;
        if(index>=playlist.files.size()||playlist.files[index]!=track->file){
            const auto found=std::find(playlist.files.begin(),playlist.files.end(),track->file);
            index=size_t(found-playlist.files.begin());
        }
        if(index!=playing_index){
            ++loop_revision;
            loop_enabled=loop_a_set=loop_b_set=false;
            engine.set_loop_segment(false);
            if(index<playlist.files.size())playlist.selected=index;
            playlist.ensure_visible(visible());
        }
        playing_index=index;
        current_meta=track->metadata;
        scope_file=track->file;
        if(scope_stream.started())scope_stream.stop();
        info_scroll_since=Clock::now();
    }
    void skip(int direction) {
        if(playlist.files.empty())return;
        size_t base=playing_index<playlist.files.size()?playing_index:playlist.selected;
        if(shuffle&&direction>0&&playlist.files.size()>1){
            std::uniform_int_distribution<size_t> dist(0,playlist.files.size()-2);
            size_t x=dist(rng);if(x>=base)++x;playlist.selected=x;
        } else if(direction>0)playlist.selected=(base+1)%playlist.files.size();
        else playlist.selected=base?base-1:playlist.files.size()-1;
        start_selected(0);
    }
    void open_files() {
        if(file_picker.valid())return;
        std::vector<std::string> command;
        if(exists_cmd("kdialog")){
            command={"kdialog","--getopenfilename",".",
                picker_filter(),
                "--multiple","--separate-output"};
        } else if(exists_cmd("zenity")){
            command={"zenity","--file-selection","--multiple","--separator=\n"};
        } else {
            note="Use command line: chinamp ~/Music";
            return;
        }
        file_picker=std::async(std::launch::async,[this,command]{
            return capture(command,-1,0ms,&closing);
        });
    }
    void poll_file_picker(){
        if(!file_picker.valid()||file_picker.wait_for(0ms)!=std::future_status::ready)return;
        std::istringstream paths(file_picker.get());
        std::string path;
        const size_t previous=playlist.files.size();
        while(std::getline(paths,path))playlist.add_file(trim(std::move(path)));
        if(playlist.files.size()>previous){
            playlist.selected=previous;
            playlist.ensure_visible(visible());
            engine.set_order(playlist.files,shuffle);
        }
    }
    void poll_loop_search(){
        if(!loop_search.valid()||loop_search.wait_for(0ms)!=std::future_status::ready)return;
        const double found=loop_search.get();
        if(search_revision!=loop_revision)return;
        if(found<=loop_a+.1){note="No convincing loop boundary";return;}
        loop_b=found;loop_b_set=true;note="Suggested loop B (waveform matching)";
    }
    void apply_preset(int which) {
        static constexpr std::array<int,11> flat={0,0,0,0,0,0,0,0,0,0,0};
        static constexpr std::array<int,11> bass={-2,7,5,3,0,-1,-2,-1,0,0,0};
        static constexpr std::array<int,11> vocal={0,-5,-3,-2,0,2,5,4,1,-1,-2};
        const auto& preset=which==1?bass:which==2?vocal:flat;
        for(size_t i=0;i<11;i++)engine.eq[i].store(preset[i]);
    }
    void update_pitch_preview(int x){
        const int px=355,pw=std::max(80,ew-px-17);
        pitch_preview=adjustment_value(x,px,pw);
    }
    void restart_at_current_position(){
        if(playing_index>=playlist.files.size()||!engine.active())return;
        bool paused=engine.is_paused();double seek=engine.position();
        playlist.selected=playing_index;
        start_selected(seek,paused);
    }
    void update_speed_preview(int x){
        const int sx=287,sw=std::max(80,ew-sx-17);
        speed_preview=adjustment_value(x,sx,sw);
    }
    void commit_speed(){
        dragging_speed=false;
        int old=engine.set_speed(speed_preview);
        if(old!=speed_preview)restart_at_current_position();
    }
    void toggle_vinyl(){
        if(!engine.has_vinyl_support()){note="FFmpeg lacks adeclick";return;}
        engine.set_vinyl(!engine.vinyl());
        restart_at_current_position();
    }
    void commit_pitch(){
        dragging_pitch=false;
        if(!engine.has_pitch_support()){
            note="Your FFmpeg lacks the Rubber Band audio filter";
            return;
        }
        int previous=engine.set_pitch(pitch_preview);
        if(previous!=pitch_preview)restart_at_current_position();
    }
    void update_eq(int x,int y) {
        const int top=eq_slider_top,range=eh-33-top;
        int band=std::clamp(int(std::lround(double(x-47)*10/(ew-91))),0,10);
        int gain=std::clamp(12-int(std::lround(double(y-top)*24/range)),-12,12);
        engine.eq[band].store(gain);drag_band=band;
    }
    void loop_command(int which){
        if(playlist.files.empty())return;
        double at=engine.position(),dur=engine.track_duration.load();
        if(which==0){
            ++loop_revision;
            loop_a=std::clamp(at,0.,std::max(0.,dur-0.25));loop_a_set=true;
            loop_b_set=false;loop_enabled=false;engine.set_loop_segment(false);note="Loop A marked";
        } else if(which==1){
            if(!loop_a_set){note="Mark A first";return;}
            if(at<=loop_a+.1){note="B must be after A";return;}
            ++loop_revision;
            loop_b=std::min(at,dur);loop_b_set=true;note="Loop B marked";
        } else if(which==2){
            if(!loop_a_set||!loop_b_set){note="Set A and B first";return;}
            loop_enabled=!loop_enabled;engine.set_loop_segment(loop_enabled);
            note=loop_enabled?"Loop enabled":"Loop disabled";
        } else if(which==3){
            if(!loop_a_set){note="Set A before finding B";return;}
            if(loop_search.valid())return;
            const size_t index=playing_index<playlist.files.size()?playing_index:playlist.selected;
            const auto path=playlist.files[index];
            const double start=loop_a;
            search_revision=loop_revision;
            note="Finding loop B";
            loop_search=std::async(std::launch::async,[this,path,start,dur]{
                return find_matching_loop_end(path,start,dur,&closing);
            });
        } else if(which==4){
            if(!loop_a_set||!loop_b_set||loop_b<=loop_a){note="Set A and B first";return;}
            if(export_status.load()==1){note="An export is already running";return;}
            if(export_worker.joinable())export_worker.join();
            size_t index=playing_index<playlist.files.size()?playing_index:playlist.selected;
            const auto source=playlist.files[index];
            const char* home=std::getenv("HOME");
            fs::path directory=fs::path(home&&*home?home:".")/"Music"/"chinAMP Loops";
            std::error_code ec;fs::create_directories(directory,ec);
            if(ec){note="Unable to create loop export folder";return;}
            std::string name=fs::path(source).stem().string();
            if(name.size()>90)name=name.substr(0,90);
            for(char& ch:name)if(ch=='/' || ch==char(92) || ch==char(10) || ch==char(13))ch='_';
            std::string base=name+" ["+stamp(loop_a)+"-"+stamp(loop_b)+"]";
            for(char& ch:base)if(ch==':')ch='-';
            std::ostringstream start,duration;
            start<<std::fixed<<std::setprecision(5)<<loop_a;
            duration<<std::fixed<<std::setprecision(5)<<(loop_b-loop_a);
            std::vector<std::string> args={"ffmpeg","-nostdin","-hide_banner","-loglevel","error","-y",
                "-ss",start.str()};
            append_media_input(args,source);
            args.insert(args.end(),{"-t",duration.str(),"-vn","-sn","-dn"});
            if(engine.vinyl()&&engine.has_vinyl_support())
                args.insert(args.end(),{"-af","adeclick=window=55:overlap=75:arorder=2:threshold=3:burst=2"});
            args.insert(args.end(),{"-ac","2","-ar","44100","-c:a","pcm_s24le","-f","wav","/proc/self/fd/1"});
            export_status.store(1);note="Exporting 24-bit WAV...";
            export_worker=std::thread([this,args,source,directory,base]{
                const LocalMedia input(source);
                const TemporaryFile output((directory/".loop-XXXXXX").string());
                const pid_t child=input.get()>=0&&output.get()>=0?spawn(args,input.get(),output.get()):-1;
                bool success=false;
                if(child>=0&&finish_child(child,Clock::now()+10min,&closing)&&!closing.load()){
                    for(int n=1;n<=1000;++n){
                        const auto name=base+(n==1?"":" ("+std::to_string(n)+")")+".wav";
                        const auto destination=directory/name;
                        if(output.publish_new(destination)){success=true;break;}
                        if(errno!=EEXIST)break;
                    }
                }
                export_status.store(success?2:-1);
            });
        }
    }
    void click(Window w,int x,int y,int button_number) {
        if(button_number==1&&y<=26){
            if(w==embedded_panels[0]&&x>=ew-74){set_docked(0,false);return;}
            if(w==embedded_panels[1]&&x>=lw-74){set_docked(1,false);return;}
            if(w==embedded_panels[scopes_panel]&&x>=scopes_width()-74){
                set_docked(scopes_panel,false);return;
            }
        }
        if(w==scopes_win)return;
        if(w==main) {
            if(button_number!=1)return;
            if(y>=3&&y<23&&x>=mw-217&&x<mw-77){
                cycle_output_rate();
                return;
            }
            if(y<=26 && x>=mw-74){
                const bool attach=!panels_linked();
                for(size_t panel=0;panel<panel_count;++panel)set_docked(panel,attach,false);
                layout_panels(true);
                note=attach?"Panels linked":"Panels floating";
                return;
            }
            int vizw=std::max(180,mw-300);
            if(y>=67&&y<=131&&x>=13&&x<=13+vizw){set_visual_mode(VisualMode((int(visual_mode)+1)%(int(VIS_INFO)+1)));return;}
            if(y>=panel_toggle_y&&y<panel_toggle_y+panel_toggle_height){
                for(size_t i=0;i<panel_count;++i){
                    const int left=mw-toggle_offsets[i];
                    if(x>=left&&x<left+toggle_widths[i]){
                        const size_t panel=toggle_panels[i];
                        set_panel_visible(panel,!panel_visible(panel));
                        return;
                    }
                }
            }
            int vx=13+std::max(180,mw-300)+13+44;
            int vw=(mw-41)-vx-5; // exactly matches the drawn volume bar
            if(y>=106&&y<=125&&x>=vx&&x<=vx+vw) {
                engine.volume.store(std::clamp((x-vx-3)*100/std::max(1,vw-6),0,100));return;
            }
            if(y>=142&&y<=155&&x>=13&&x<=mw-13) {
                double dur=engine.track_duration.load();
                if(dur>0&&!playlist.files.empty()&&playing_index<playlist.files.size()) {
                    playlist.selected=playing_index;
                    start_selected(std::max(0.,dur*double(x-13)/(mw-26)));
                }
                return;
            }
            if(y>=156&&y<=184) {
                const int width=(mw-26-82-30)/5;
                int index=(x-13)/(width+6);
                if(x<13)return;
                if(index<5&&x>=13+index*(width+6)&&
                   x<13+index*(width+6)+width) {
                    switch(index){
                    case 0:skip(-1);break;
                    case 1:
                        if(!engine.active())start_selected();
                        else if(engine.is_paused())engine.pause_toggle();
                        break;
                    case 2:if(engine.active()&&!engine.is_paused())engine.pause_toggle();break;
                    case 3:engine.stop();resume.reset();++loop_revision;playing_index=size_t(-1);note="Stopped";break;
                    case 4:skip(1);break;
                    }
                } else if(x>=13+5*(width+6)&&x<=13+5*(width+6)+82){
                    shuffle=!shuffle;
                    engine.set_order(playlist.files,shuffle);
                }
            }
        } else if(w==eq_win) {
            if(y>=65&&y<=97&&x>=190&&button_number==3){
                speed_preview=0;commit_speed();return;
            }
            if(y>=34&&y<=59&&x>=300&&button_number==3){
                pitch_preview=0;commit_pitch();return;
            }
            if(button_number!=1)return;
            if(y>=34&&y<=59) {
                if(x>=11&&x<75)engine.eq_on.store(!engine.eq_on.load());
                else if(x>=80&&x<145)apply_preset(0);
                else if(x>=150&&x<215)apply_preset(1);
                else if(x>=220&&x<285)apply_preset(2);
                else if(x>=350 && engine.has_pitch_support()){
                    dragging_pitch=true;update_pitch_preview(x);
                }
            } else if(y>=65&&y<=90){
                if(x>=11&&x<121)toggle_vinyl();
                else if(x>=287){dragging_speed=true;update_speed_preview(x);}
            } else if(y>=104&&y<=eh-26){dragging_eq=true;update_eq(x,y);}
        } else if(w==list_win) {
            size_t show=visible();
            if(button_number==4){playlist.top=playlist.top>=3?playlist.top-3:0;return;}
            if(button_number==5){
                playlist.top=std::min(playlist.top+3,playlist.files.size()>show?
                                  playlist.files.size()-show:size_t(0));return;
            }
            if(button_number!=1)return;
            if(y>=34&&y<34+int(show*20)&&x<lw-32) {
                size_t index=playlist.top+size_t((y-34)/20);
                if(index<playlist.files.size()) {
                    auto now=std::chrono::steady_clock::now();
                    bool dbl=click_track==index&&(now-last_click)<400ms;
                    playlist.selected=index;click_track=index;last_click=now;
                    if(dbl)start_selected();
                }
            } else if(y>=lh-118&&y<lh-95&&x>=lw-139&&x<lw-12){
                engine.playlist_gap.store(!engine.playlist_gap.load());
            } else if(y>=lh-89&&y<=lh-62){
                const int gap=5,bw=(lw-24-4*gap)/5;
                if(x>=12){int which=(x-12)/(bw+gap);
                    if(which>=0&&which<5&&x<12+which*(bw+gap)+bw)loop_command(which);}
            } else if(y>=lh-55&&y<=lh-28) {
                const int gap=5,bw=(lw-24-4*gap)/5;
                int which=(x-12)/(bw+gap);
                if(x<12||which>4||which<0||
                   x>=12+which*(bw+gap)+bw)return;
                switch(which){
                case 0:open_files();break;
                case 1:engine.stop();resume.reset();++loop_revision;playing_index=size_t(-1);playlist.remove_selected();break;
                case 2:engine.stop();resume.reset();++loop_revision;playing_index=size_t(-1);
                       playlist.files.clear();playlist.selected=playlist.top=0;break;
                case 3:{
                    std::string current=playing_index<playlist.files.size()?
                                        playlist.files[playing_index]:"";
                    std::shuffle(playlist.files.begin(),playlist.files.end(),rng);
                    playing_index=size_t(-1);
                    if(!current.empty()){
                        auto it=std::find(playlist.files.begin(),playlist.files.end(),current);
                        if(it!=playlist.files.end())playing_index=size_t(it-playlist.files.begin());
                    }
                    playlist.selected=0;playlist.top=0;
                    engine.set_order(playlist.files,shuffle);
                    break;
                }
                case 4:note=save_session()?"Session saved":"Could not save session";break;
                }
            }
        }
    }
    void key(Window w,XKeyEvent event) {
        KeySym k=XLookupKeysym(&event,0);
        if(k==XK_Escape){
            if(w==scopes_win)set_panel_visible(scopes_panel,false);
            else if(event.window==main)alive=false;
            return;
        }
        if(k==XK_c||k==XK_C){
            set_panel_visible(scopes_panel,!show_scopes);
            return;
        }
        if(k==XK_i||k==XK_I){
            set_visual_mode(visual_mode==VIS_INFO?VIS_SPECTRUM:VIS_INFO);
            return;
        }
        if(w==scopes_win)return;
        if(w==list_win) {
            size_t show=visible();
            if(k==XK_Up&&playlist.selected>0)--playlist.selected;
            else if(k==XK_Down&&playlist.selected+1<playlist.files.size())++playlist.selected;
            else if(k==XK_Page_Up){playlist.selected=playlist.selected>show?playlist.selected-show:0;}
            else if(k==XK_Page_Down){playlist.selected=std::min(playlist.selected+show,playlist.files.empty()?size_t(0):playlist.files.size()-1);}
            else if(k==XK_Home)playlist.selected=0;
            else if(k==XK_End&&!playlist.files.empty())playlist.selected=playlist.files.size()-1;
            else if(k==XK_Return||k==XK_KP_Enter)start_selected();
            else if(k==XK_Delete){engine.stop();resume.reset();++loop_revision;playing_index=size_t(-1);playlist.remove_selected();}
            else if(k==XK_a||k==XK_A)open_files();
            playlist.ensure_visible(show);
        } else {
            if(k==XK_space) {if(engine.active())engine.pause_toggle();else start_selected();}
            else if(k==XK_Right){if(engine.track_duration.load()>0)start_selected(std::min(engine.track_duration.load(),engine.position()+5));}
            else if(k==XK_Left){if(engine.track_duration.load()>0)start_selected(std::max(0.,engine.position()-5));}
        }
    }
    static constexpr size_t max_state_bytes=16*1024*1024;
    bool save_session(){
        sync_playback();
        if(!playlist.save())return false;
        std::ostringstream data;
        data.imbue(std::locale::classic());
        data<<"chinamp-state 1\n";
        data<<"audio "<<engine.output_rate()<<' '<<engine.volume.load()<<' '<<engine.eq_on.load()
            <<' '<<engine.pitch()<<' '<<engine.speed()<<' '<<engine.vinyl()<<' '<<shuffle
            <<' '<<int(visual_mode)<<'\n';
        data<<"eq";
        for(const auto& gain:engine.eq)data<<' '<<gain.load();
        data<<'\n';
        data<<"panels "<<show_eq<<' '<<show_list<<' '<<docked[0]<<' '<<docked[1]<<' '
            <<playlist_below_eq<<' '<<playlist_with_eq<<'\n';
        const auto player=rect_of(0),equalizer=rect_of(1),list=rect_of(2);
        data<<"windows "<<player.x<<' '<<player.y<<' '<<mw<<' '<<mh<<' '
            <<equalizer.x<<' '<<equalizer.y<<' '<<floating_eq_width<<' '<<eh<<' '
            <<list.x<<' '<<list.y<<' '<<floating_playlist_width<<' '<<floating_playlist_height<<'\n';
        const auto scopes=rect_of(int(scopes_panel)+1);
        data<<"scopes "<<show_scopes<<' '<<docked[scopes_panel]<<' '<<scopes.x<<' '<<scopes.y<<' '
            <<floating_scopes_width<<' '<<scopes_height<<'\n';
        data<<"panel-sizing 1\n";
        data<<"gap "<<engine.playlist_gap.load()<<'\n';
        data<<"scroll "<<playlist.top<<'\n';
        if(!playlist.files.empty()){
            size_t index=playlist.selected;
            double position=0;
            if(engine.active()&&playing_index<playlist.files.size()){
                index=playing_index;
                position=engine.position();
            } else if(resume&&resume->first==index)position=resume->second;
            if(index<playlist.files.size()){
                data<<std::setprecision(12)<<"track "<<index<<' '<<position<<' '
                    <<std::quoted(playlist.files[index])<<'\n';
                if(index==playing_index)
                    data<<"loop "<<loop_a_set<<' '<<loop_a<<' '<<loop_b_set<<' '<<loop_b<<' '
                        <<loop_enabled<<'\n';
            }
        }
        std::string serialized=data.str();
        for(const auto& path:playlist.files){
            if(!played_files.count(path))continue;
            std::ostringstream entry;
            entry<<"played "<<std::quoted(path)<<'\n';
            const auto row=entry.str();
            if(row.size()>max_state_bytes-serialized.size())break;
            serialized+=row;
        }
        const std::string directory=home_cfg();
        const TemporaryFile output(directory+"/.state-XXXXXX");
        return output.get()>=0&&write_all(output.get(),serialized)&&fsync(output.get())==0&&
            rename(output.name().c_str(),(directory+"/state.conf").c_str())==0;
    }
    void restore_session(){
        const LocalMedia file(home_cfg()+"/state.conf");
        struct stat info{};
        if(file.get()<0||fstat(file.get(),&info)!=0||info.st_size<=0||uintmax_t(info.st_size)>max_state_bytes)return;
        std::ifstream stream("/proc/self/fd/"+std::to_string(file.get()),std::ios::binary);
        std::string bytes(size_t(info.st_size),'\0');
        stream.read(bytes.data(),std::streamsize(bytes.size()));
        bytes.resize(size_t(stream.gcount()));
        std::istringstream rows(bytes);
        std::string line;
        if(!std::getline(rows,line)||line!="chinamp-state 1")return;
        bool attach_eq=false,attach_list=false,have_geometry=false,have_track=false;
        bool attach_scopes=false,have_scopes_state=false,legacy_scopes=false,compact_panel_sizes=false;
        while(std::getline(rows,line)){
            std::istringstream fields(line);
            fields.imbue(std::locale::classic());
            std::string key;
            fields>>key;
            if(key=="audio"){
                int rate,volume,pitch,speed,visual;
                bool eq,vinyl,random;
                if(fields>>rate>>volume>>eq>>pitch>>speed>>vinyl>>random>>visual){
                    engine.set_output_rate(rate);
                    engine.volume.store(std::clamp(volume,0,100));
                    engine.eq_on.store(eq);
                    engine.set_pitch(pitch);
                    engine.set_speed(speed);
                    engine.set_vinyl(vinyl);
                    shuffle=random;
                    // 0.6.1 saved its separate scope window as visualizer mode 6.
                    legacy_scopes=visual==6;
                    set_visual_mode(legacy_scopes?VIS_SPECTRUM:VisualMode(std::clamp(visual,0,int(VIS_INFO))));
                }
            } else if(key=="scopes"){
                bool visible,attached;
                int x,y;
                if(fields>>visible>>attached>>x>>y){
                    show_scopes=visible;
                    attach_scopes=attached;
                    sx=std::clamp(x,0,std::max(0,DisplayWidth(d,screen)-80));
                    sy=std::clamp(y,0,std::max(0,DisplayHeight(d,screen)-48));
                    int width,height;
                    if(fields>>width>>height){
                        floating_scopes_width=std::clamp(width,480,4096);
                        scopes_height=std::clamp(height,min_scopes_height,2160);
                    }
                    have_scopes_state=true;
                }
            } else if(key=="panel-sizing"){
                int sizing;
                if(fields>>sizing)compact_panel_sizes=sizing>=1;
            } else if(key=="gap"){
                bool gap;
                if(fields>>gap)engine.playlist_gap.store(gap);
            } else if(key=="eq"){
                for(auto& gain:engine.eq){
                    int value;
                    if(!(fields>>value))break;
                    gain.store(std::clamp(value,-12,12));
                }
            } else if(key=="panels"){
                bool equalizer,list,eq_docked,list_docked,below,with_eq;
                if(fields>>equalizer>>list>>eq_docked>>list_docked>>below>>with_eq){
                    show_eq=equalizer;
                    show_list=list;
                    attach_eq=eq_docked;
                    attach_list=list_docked;
                    playlist_below_eq=list_docked&&below;
                    playlist_with_eq=playlist_below_eq&&with_eq;
                }
            } else if(key=="windows"){
                Rect player{},equalizer{},list{};
                const auto read_rect=[&](Rect& rect){
                    return bool(fields>>rect.x>>rect.y>>rect.w>>rect.h);
                };
                if(read_rect(player)&&read_rect(equalizer)&&read_rect(list)){
                    const int max_x=std::max(0,DisplayWidth(d,screen)-80);
                    const int max_y=std::max(0,DisplayHeight(d,screen)-48);
                    mx=std::clamp(player.x,0,max_x);my=std::clamp(player.y,0,max_y);
                    mw=std::clamp(player.w,480,4096);mh=std::clamp(player.h,185,2160);
                    ex=std::clamp(equalizer.x,0,max_x);ey=std::clamp(equalizer.y,0,max_y);
                    ew=floating_eq_width=std::clamp(equalizer.w,480,4096);
                    eh=std::clamp(equalizer.h,min_eq_height,2160);
                    lx=std::clamp(list.x,0,max_x);ly=std::clamp(list.y,0,max_y);
                    lw=floating_playlist_width=std::clamp(list.w,400,4096);
                    lh=floating_playlist_height=std::clamp(list.h,185,2160);
                    have_geometry=true;
                }
            } else if(key=="scroll"){
                size_t top;
                if(fields>>top)playlist.top=std::min(top,playlist.files.size());
            } else if(key=="played"){
                std::string path;
                if(played_files.size()<Playlist::max_tracks&&fields>>std::quoted(path)&&
                   valid_input_path(path))played_files.insert(std::move(path));
            } else if(key=="track"){
                size_t index;
                double position;
                std::string path;
                if(!(fields>>index>>position>>std::quoted(path))||!valid_input_path(path)||
                   !std::isfinite(position)||position<0||position>3155760000.)continue;
                if(index>=playlist.files.size()||playlist.files[index]!=path)
                    index=size_t(std::find(playlist.files.begin(),playlist.files.end(),path)-playlist.files.begin());
                if(index>=playlist.files.size())continue;
                playlist.selected=playing_index=index;
                have_track=true;
                if(position>0){
                    resume=std::make_pair(index,position);
                    note="Press Play to resume";
                }
            } else if(key=="loop"&&have_track){
                bool a_set,b_set,enabled;
                double a,b;
                if(fields>>a_set>>a>>b_set>>b>>enabled&&std::isfinite(a)&&std::isfinite(b)&&
                   a>=0&&b>=0&&a<=3155760000.&&b<=3155760000.){
                    loop_a=a;loop_b=b;
                    loop_a_set=a_set;
                    loop_b_set=a_set&&b_set&&b>a;
                    loop_enabled=loop_b_set&&enabled;
                }
            }
        }
        // Migrate the old default once. A later explicit resize to 257 is saved as is.
        if(!compact_panel_sizes){
            if(eh==old_panel_height)eh=default_panel_height;
            if(scopes_height==old_panel_height)scopes_height=default_panel_height;
        }
        if(have_geometry){
            XMoveWindow(d,main,mx,my);
            XMoveResizeWindow(d,floating_panels[0],ex,ey,ew,eh);
            XMoveResizeWindow(d,floating_panels[1],lx,ly,lw,lh);
            observed_eq_height=eh;
        }
        if(have_scopes_state){
            XMoveResizeWindow(d,floating_panels[scopes_panel],sx,sy,floating_scopes_width,scopes_height);
            XSizeHints hints{};
            long supplied=0;
            if(XGetWMNormalHints(d,floating_panels[scopes_panel],&hints,&supplied)){
                hints.flags|=USPosition;
                XSetWMNormalHints(d,floating_panels[scopes_panel],&hints);
            }
        } else show_scopes=legacy_scopes;
        set_docked(0,attach_eq,false);
        set_docked(1,attach_list,false);
        set_docked(scopes_panel,attach_scopes,false);
        layout_panels(true);
        if(have_geometry){
            for(Window window:{main,floating_panels[0],floating_panels[1]}){
                XSizeHints hints{};
                long supplied=0;
                if(XGetWMNormalHints(d,window,&hints,&supplied)){
                    hints.flags|=USPosition;
                    XSetWMNormalHints(d,window,&hints);
                }
            }
        }
        playlist.ensure_visible(visible());
    }
    void loop() {
        using Clock=std::chrono::steady_clock;
        auto next_frame=Clock::now();
        pollfd x_input{ConnectionNumber(d),POLLIN,0};
        while(alive) {
            sync_playback();
            poll_file_picker();
            poll_loop_search();
            for(int batch=0;batch<64&&alive&&XPending(d);++batch){
                XEvent e;XNextEvent(d,&e);
                if(e.type==ClientMessage){
                    if(Atom(e.xclient.data.l[0])==wm_delete&&
                       e.xclient.message_type==XInternAtom(d,"WM_PROTOCOLS",False)) {
                        if(e.xclient.window==main)alive=false;
                        else if(e.xclient.window==eq_win)set_panel_visible(0,false);
                        else if(e.xclient.window==list_win)set_panel_visible(1,false);
                        else if(e.xclient.window==scopes_win)set_panel_visible(scopes_panel,false);
                    } else if(e.xclient.message_type==xdnd_enter ||
                              e.xclient.message_type==xdnd_position||
                              e.xclient.message_type==xdnd_drop||
                              e.xclient.message_type==xdnd_leave)
                        on_dnd(e.xclient);
                } else if(e.type==SelectionNotify)on_selection(e.xselection);
                else if(e.type==PropertyNotify)on_property(e.xproperty);
                // Let the window manager own focus. Raising the other panels
                // here can make a focus-follows-mouse manager refocus them.
                else if(e.type==FocusIn&&e.xfocus.mode==NotifyNormal)
                    focused=e.xfocus.window;
                else if(e.type==FocusOut&&e.xfocus.mode==NotifyNormal&&focused==e.xfocus.window)
                    focused=0;
                else if(e.type==ConfigureNotify)configure_window(e.xconfigure);
                else if(e.type==MapNotify){
                    if(e.xmap.window==main)player_mapped=true;
                    if(e.xmap.window==scopes_win)scopes_mapped=true;
                    panel_mapped(e.xmap.window);
                }
                else if(e.type==UnmapNotify){
                    if(e.xunmap.window==main){
                        player_mapped=false;
                        panel_resize.reset();
                        if(docked[scopes_panel])scope_stream.stop();
                    } else if(e.xunmap.window==scopes_win){
                        scopes_mapped=false;
                        scope_stream.stop();
                    }
                }
                else if(e.type==ButtonPress){
                    const Window clicked=e.xbutton.window;
                    const bool child=std::find(embedded_panels.begin(),embedded_panels.end(),clicked)!=embedded_panels.end();
                    keyboard_panel=child?clicked:0;
                    if(!child)raise_group(clicked);
                    if(!begin_panel_resize(e.xbutton))
                        click(e.xbutton.window,e.xbutton.x,e.xbutton.y,e.xbutton.button);
                }
                else if(e.type==ButtonRelease){
                    if(panel_resize&&e.xbutton.button==Button1){
                        resize_docked_panel(e.xbutton.y_root);
                        panel_resize.reset();
                    }
                    dragging_eq=false;
                    if(dragging_pitch)commit_pitch();
                    if(dragging_speed)commit_speed();
                }
                else if(e.type==MotionNotify){
                    if(panel_resize)resize_docked_panel(e.xmotion.y_root);
                    else if(e.xmotion.window==eq_win){
                        if(dragging_eq)update_eq(e.xmotion.x,e.xmotion.y);
                        if(dragging_pitch)update_pitch_preview(e.xmotion.x);
                        if(dragging_speed)update_speed_preview(e.xmotion.x);
                    }
                }
                else if(e.type==KeyPress){
                    const Window target=(e.xkey.window==main||e.xkey.window==playlist_parent)&&keyboard_panel?
                        keyboard_panel:e.xkey.window;
                    key(target,e.xkey);
                }
            }
            const auto now=Clock::now();
            if(drop_deadline!=Clock::time_point{}&&now>=drop_deadline)finish_drop(false);
            if(player_resize&&now>=player_resize_deadline)update_player_size();
            if(eq_resize_height&&now>=eq_resize_deadline)update_eq_size();
            for(size_t i=0;i<dock_after.size();++i){
                if(dock_after[i]==Clock::time_point{} || now<dock_after[i])continue;
                dock_after[i]={};
                detect_dock(i,i==1&&playlist_snap_from_eq);
            }
            if(export_status.load()==2){
                export_status.store(0);note="WAV saved in ~/Music/chinAMP Loops";
            }else if(export_status.load()==-1){
                export_status.store(0);note="WAV export failed; see terminal";
            }
            if(loop_enabled&&loop_a_set&&loop_b_set&&engine.active()&&
                engine.position()>=loop_b && playing_index<playlist.files.size()){
                playlist.selected=playing_index;start_selected(loop_a);
            } else if(engine.ended()){
                if(loop_enabled&&loop_a_set&&loop_b_set&&playing_index<playlist.files.size()){
                    playlist.selected=playing_index;start_selected(loop_a);
                } else {
                    engine.stop();
                    playing_index=size_t(-1);
                    note="No playable tracks";
                }
            }
            if(now>=next_frame){
                next_frame=now+16ms;
                redraw();
            }
            XFlush(d);
            if(!XPending(d)){
                // Wake on a movement event even when the next redraw is still pending.
                const auto wait=std::chrono::ceil<std::chrono::milliseconds>(next_frame-Clock::now());
                poll(&x_input,1,int(std::max(wait,0ms).count()));
            }
        }
        closing.store(true);
        if(file_picker.valid())file_picker.wait();
        if(loop_search.valid())loop_search.wait();
        if(!save_session())std::cerr<<"Could not save session\n";
        scope_stream.stop();
        engine.stop();
        if(export_worker.joinable())export_worker.join();
        if(font_set)XFreeFontSet(d,font_set);
        if(font)XFreeFont(d,font);
        for(Pixmap pm:buffers)if(pm)XFreePixmap(d,pm);
        XFreeGC(d,gc);
        for(Window w:floating_panels)XDestroyWindow(d,w);
        XDestroyWindow(d,main);XCloseDisplay(d);
    }
};
static int self_test() {
    struct GridFixture { int channels,rows,columns; };
    for(const GridFixture fixture:{
        GridFixture{1,1,1},GridFixture{4,1,4},GridFixture{5,1,5},
        GridFixture{6,3,2},GridFixture{8,2,4},GridFixture{9,3,3},
        GridFixture{10,2,5},GridFixture{13,2,7},GridFixture{14,2,7},
        GridFixture{16,2,8},GridFixture{24,4,6},GridFixture{26,4,7},
        GridFixture{28,7,4},GridFixture{31,4,8},GridFixture{32,8,4},
        GridFixture{40,8,4}
    }){
        const auto grid=choose_scope_grid(fixture.channels);
        if(grid.rows!=fixture.rows||grid.columns!=fixture.columns)return 33;
    }
    for(int count=1;count<=max_scope_channels;++count){
        const auto grid=choose_scope_grid(count);
        const int cells=grid.rows*grid.columns;
        if(grid.rows<1||grid.rows>8||grid.columns<1||grid.columns>8||
           cells<count||cells-count>=grid.columns)return 34;
        if(cells==count)continue;
        for(int columns=1;columns<=8;++columns){
            if(count%columns==0&&count/columns<=8)return 34;
        }
    }
    Playlist pl;
    pl.files.resize(120000,"/fake/song.flac");
    pl.selected=119999;pl.ensure_visible(17);
    if(pl.files.size()!=120000||pl.selected!=119999||pl.top!=119983)return 10;
    pl.remove_selected();
    if(pl.files.size()!=119999||pl.selected!=119998)return 11;
    Biquad eq;eq.set(1000,0);
    for(int i=0;i<5000;i++) {
        float x=float(std::sin(2*PI*997*i/STANDARD_RATE)*0.3);
        if(std::abs(eq.process(x)-x)>0.0001)return 12;
    }
    if(drop_path("file:///tmp/hello%20world.flac")!=
       std::optional<std::string>("/tmp/hello world.flac"))return 15;
    if(drop_path("file://evil.example/secret.flac")||drop_path("https://example.com/a"))return 16;
    std::array<float,FFT_N> samples{};
    auto silent=spectrum(samples);
    if(std::any_of(silent.begin(),silent.end(),[](float v){return v!=0;}))return 13;
    for(int i=0;i<FFT_N;i++)samples[i]=float(std::sin(2*PI*13*i/FFT_N));
    auto spec=spectrum(samples);
    if(*std::max_element(spec.begin(),spec.end())<0.1f)return 14;
    if(const char* fixture=std::getenv("CHINAMP_HARDENING_FIXTURE")){
        for(int family:{AF_INET,AF_INET6}){
            const int fd=socket(family,SOCK_STREAM|SOCK_CLOEXEC,0);
            if(fd>=0){close(fd);return 20;}
            if(errno!=EAFNOSUPPORT)return 21;
        }
        int pair[2];
        if(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)!=0)return 22;
        close(pair[0]);close(pair[1]);
        if(drop_path("file:///tmp/invalid%")||drop_path("file:///tmp/line%0Abreak.wav"))return 23;
        Playlist imported;
        imported.add_file(fixture);
        if(imported.files.size()!=1||basename(imported.files.front())!="good.wav"||!imported.save())return 24;
        const auto begin=Clock::now();
        capture({"sleep","5"},-1,100ms);
        if(Clock::now()-begin>2s)return 25;
        std::cout<<"PASS: direct IP sockets blocked, local sockets allowed, input and save checks passed\n";
    }
    const char* first=std::getenv("CHINAMP_GAPLESS_FIRST");
    const char* second=std::getenv("CHINAMP_GAPLESS_SECOND");
    if(first&&second){
        Engine test;
        const char* rate_value=std::getenv("CHINAMP_TEST_RATE");
        const std::string rate_setting=rate_value?rate_value:"";
        const int rate=rate_setting=="192000"?HIGH_RATE:rate_setting=="96000"?MID_RATE:STANDARD_RATE;
        test.set_output_rate(rate);
        if(!test.backend_ready()||!test.test_output())return 26;
        test.stopping.store(false);
        test.volume.store(100);
        const bool gaps=std::getenv("CHINAMP_TEST_GAP")!=nullptr;
        test.playlist_gap.store(gaps);
        const char* damaged=std::getenv("CHINAMP_GAPLESS_DAMAGED");
        test.set_order(damaged?std::vector<std::string>{first,damaged,second}:
                               std::vector<std::string>{first,second},false);
        test.decode_thread=std::thread([&]{test.decode_order(0,first,0.);});
        const auto deadline=std::chrono::steady_clock::now()+6s;
        bool ready=false;
        do {
            {
                std::lock_guard<std::mutex> guard(test.pcm_lock);
                ready=test.stored>=size_t(rate);
            }
            if(!ready)std::this_thread::sleep_for(5ms);
        } while(!ready&&std::chrono::steady_clock::now()<deadline);
        if(!ready){std::cerr<<"Gapless test did not receive PCM\n";return 18;}
        const size_t frames_a=size_t(rate)/4+1,frames_b=size_t(rate)/3+3;
        const size_t gap=gaps?size_t(rate)/2:0,period=frames_a+frames_b+gap*2;
        std::vector<float> samples(size_t(rate/STANDARD_RATE)*1024);
        auto next=std::chrono::steady_clock::now();
        for(size_t start=0;start<2*period;start+=samples.size()/2){
            test.render(samples.data(),samples.size());
            for(size_t i=0;i<samples.size()/2;++i){
                const size_t offset=(start+i)%period;
                float expected=0.f;
                if(offset<frames_a)expected=.25f;
                if(offset>=frames_a+gap&&offset<frames_a+gap+frames_b)expected=-.5f;
                if(std::abs(samples[2*i]-expected)>.0001f||std::abs(samples[2*i+1]-expected)>.0001f){
                    std::cerr<<"Gapless PCM mismatch at frame "<<start+i<<"\n";
                    return 19;
                }
            }
            next+=std::chrono::microseconds(int(samples.size()/2)*1000000LL/rate);
            std::this_thread::sleep_until(next);
        }
        std::cout<<"PASS: sample-exact stereo PCM with "<<(gaps?"0.5 second pauses":"gapless track boundaries")
                 <<" at "<<rate<<" Hz\n";
    }
    if(const char* directory=std::getenv("CHINAMP_TRACK_INFO_FIXTURES")){
        for(const char* name:{"tags.flac","tags.mp3"}){
            const auto path=(fs::path(directory)/name).string();
            const LocalMedia input(path);
            const auto info=read_metadata(path,input.get(),nullptr);
            if(!info||info->duration<=0||info->samplerate!=44100||
               info->text.find("Title: Notes | take \\ 2")==std::string::npos||
               info->text.find("Artist: Björk")==std::string::npos||
               info->text.find("Comment: First line\n\nLast line")==std::string::npos){
                std::cerr<<"Audio tags did not round trip from "<<name<<'\n';
                return 27;
            }
        }

        Engine test;
        if(!test.backend_ready())return 28;
        if(!test.has_module_support()){
            std::cout<<"MP3 and FLAC tags passed. Tracker tests require FFmpeg with libopenmpt.\n";
            return 77;
        }
        struct Fixture { const char* name; const char* text; int rate; };
        for(const Fixture module:{
            Fixture{"fixture.MOD","Opening instrument\n\nClosing instrument",STANDARD_RATE},
            Fixture{"fixture.xm","XM instrument",MID_RATE},
            Fixture{"fixture.s3m","S3M sample",HIGH_RATE}
        }){
            const auto path=(fs::path(directory)/module.name).string();
            test.set_output_rate(module.rate);
            if(!module_file(path)||!audio_file(path)||!test.test_output())return 29;
            test.set_order({path},false);
            test.stopping.store(false);
            test.decode_thread=std::thread([&]{test.decode_order(0,path,0.);});
            const auto deadline=Clock::now()+6s;
            bool ready=false;
            do {
                {
                    std::lock_guard<std::mutex> guard(test.pcm_lock);
                    ready=test.stored>=size_t(module.rate);
                }
                if(!ready)std::this_thread::sleep_for(5ms);
            } while(!ready&&Clock::now()<deadline&&!test.decoder_done.load());
            std::vector<std::string> heard;
            const auto track=test.take_track_change(heard);
            std::vector<float> pcm(size_t(module.rate)/2);
            test.render(pcm.data(),pcm.size());
            test.stop();
            if(!ready||!track||track->metadata.duration<=0||
               track->metadata.text.find(module.text)==std::string::npos||
               track->metadata.text.find("\n\n\n")!=std::string::npos||
               std::none_of(pcm.begin(),pcm.end(),[](float s){return std::abs(s)>.005f;})){
                std::cerr<<"Module playback or metadata failed for "<<module.name<<'\n';
                return 30;
            }
            std::cout<<"PASS: "<<module.name<<" decoded stereo PCM and instrument text at "<<module.rate<<" Hz\n";
        }
        struct ScopeFixture { const char* name; int channels,notes,audible; };
        for(const ScopeFixture fixture:{
            ScopeFixture{"fixture.MOD",4,1,0},
            ScopeFixture{"fixture.xm",8,1,0},
            ScopeFixture{"sixteen.xm",16,1,0},
            ScopeFixture{"thirty-two.xm",32,1,0},
            ScopeFixture{"large.xm",32,32,31},
            ScopeFixture{"forty.xm",40,40,-1},
            ScopeFixture{"sparse.xm",40,2,1},
            ScopeFixture{"silent.xm",4,0,-1},
            ScopeFixture{"surround.flac",6,-1,2}
        }){
            const auto path=(fs::path(directory)/fixture.name).string();
            const LocalMedia media(path);
            const auto metadata=read_metadata(path,media.get(),nullptr);
            if(!metadata||metadata->channels!=fixture.channels){
                std::cerr<<"Unexpected source channel count for "<<fixture.name<<'\n';
                return 31;
            }
            ScopeStream scopes;
            scopes.start(path,fixture.channels,0.);
            const auto deadline=Clock::now()+4s;
            while(!scopes.has_samples()&&scopes.note_channels()!=0&&!scopes.failed&&Clock::now()<deadline){
                scopes.advance(.25);
                std::this_thread::sleep_for(5ms);
            }
            if(scopes.failed||scopes.note_channels().value_or(-1)!=fixture.notes||
               scopes.has_samples()!=(fixture.notes!=0)){
                std::cerr<<"Unexpected scope channels or PCM for "<<fixture.name<<'\n';
                return 32;
            }
            const int displayed=std::min(scopes.note_channels().value_or(fixture.channels),max_scope_channels);
            for(int ch=0;ch<displayed;++ch){
                const auto& waveform=scopes.samples[size_t(ch)];
                const bool audible=std::any_of(waveform.begin(),waveform.end(),[](float v){return std::abs(v)>.003f;});
                if(audible!=(ch==fixture.audible)){
                    std::cerr<<"Unexpected scope PCM for "<<fixture.name<<" channel "<<ch+1<<'\n';
                    return 32;
                }
            }
            std::cout<<"PASS: isolated source-channel PCM for "<<fixture.name<<'\n';
        }
        std::cout<<"PASS: MP3 and FLAC tag text including separators, Unicode and collapsed blank lines\n";
    }
    const char* fixture=std::getenv("CHINAMP_LOOP_TEST_FILE");
    if(fixture){
        double boundary=find_matching_loop_end(fixture,0.,15.);
        double nearest=std::round(boundary/4.)*4.;
        if(boundary<2. || std::abs(boundary-nearest)>.19){
            std::cerr<<"Auto-loop candidate incorrect: "<<boundary<<"\n";
            return 17;
        }
        std::cout<<"Auto-loop suggested B="<<boundary<<" seconds\n";
    }
    std::cout<<"PASS: 120,000 tracks, 64-bit indices, EQ unity gain, "
             "1024-point FFT, URI decoding\n";
    return 0;
}
int main(int argc,char** argv) {
    std::signal(SIGPIPE,SIG_IGN);
    if(!restrict_to_local_sockets()){
        std::cerr<<"Unable to restrict chinAMP to local sockets: "<<std::strerror(errno)<<"\n";
        return 1;
    }
    if(argc==4&&std::string(argv[1])=="--module-scopes"){
        std::istringstream args(std::string(argv[2])+" "+argv[3]);
        args.imbue(std::locale::classic());
        int count;
        double start;
        return args>>count>>start&&render_tracker_scopes(STDIN_FILENO,count,start)?0:1;
    }
    if(argc==2&&std::string(argv[1])=="--module-info"){
        const auto info=read_tracker_info(STDIN_FILENO);
        if(!info)return 1;
        std::cout.imbue(std::locale::classic());
        std::cout<<std::setprecision(17)<<info->duration<<' '<<info->channels<<' '<<std::quoted(info->format)<<' '
                 <<std::quoted(info->text)<<'\n';
        return std::cout?0:1;
    }
    if(argc==2&&std::string(argv[1])=="--self-test")return self_test();
    if(argc==2&&std::string(argv[1])=="--help") {
        std::cout<<"chinAMP native Linux audio player\nUsage: chinamp [music files, folders or M3U playlists]\n"
                   "       chinamp --self-test\n";
        return 0;
    }
    if(!exists_cmd("ffmpeg")||!exists_cmd("ffprobe")){
        std::cerr<<"Install FFmpeg: sudo apt install ffmpeg\n";return 2;
    }
    App app;
    if(!app.init())return 1;
    if(!app.engine.backend_ready()){
        std::cerr<<"SDL2 audio unavailable; install libsdl2-2.0-0.\n";return 3;
    }
    app.restore_session();
    if(argc>1) {
        app.resume.reset();
        app.playing_index=size_t(-1);
        app.playlist.files.clear();
        app.playlist.selected=app.playlist.top=0;
        for(int i=1;i<argc;i++)app.playlist.add_file(argv[i]);
        if(!app.playlist.files.empty())app.start_selected(0);
    }
    app.show_windows();
    app.loop();return 0;
}
