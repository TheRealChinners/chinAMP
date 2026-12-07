#include "tracker_info.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
// ABI types from the stable libopenmpt C interface. The distro supplies the library.
struct openmpt_module;
struct openmpt_module_initial_ctl;
struct openmpt_module_ext;

// libopenmpt_ext.h's stable "interactive" interface.
struct Interactive {
    int (*set_speed)(openmpt_module_ext*,int32_t);
    int (*set_tempo)(openmpt_module_ext*,int32_t);
    int (*set_tempo_factor)(openmpt_module_ext*,double);
    double (*get_tempo_factor)(openmpt_module_ext*);
    int (*set_pitch_factor)(openmpt_module_ext*,double);
    double (*get_pitch_factor)(openmpt_module_ext*);
    int (*set_global_volume)(openmpt_module_ext*,double);
    double (*get_global_volume)(openmpt_module_ext*);
    int (*set_channel_volume)(openmpt_module_ext*,int32_t,double);
    double (*get_channel_volume)(openmpt_module_ext*,int32_t);
    int (*set_channel_mute)(openmpt_module_ext*,int32_t,int);
    int (*get_channel_mute)(openmpt_module_ext*,int32_t);
    int (*set_instrument_mute)(openmpt_module_ext*,int32_t,int);
    int (*get_instrument_mute)(openmpt_module_ext*,int32_t);
    int32_t (*play_note)(openmpt_module_ext*,int32_t,int32_t,double,double);
    int (*stop_note)(openmpt_module_ext*,int32_t);
};
using LogFunction=void(*)(const char*,void*);
using ErrorFunction=int(*)(int,void*);

class OpenMpt {
    void* library=dlopen("libopenmpt.so.0",RTLD_NOW|RTLD_LOCAL);
    template<typename Function>
    Function resolve(const char* symbol) const{
        return library?reinterpret_cast<Function>(dlsym(library,symbol)):nullptr;
    }
public:
    using Create=openmpt_module*(*)(const void*,size_t,LogFunction,void*,ErrorFunction,
                                    void*,int*,const char**,const openmpt_module_initial_ctl*);
    using ExtCreate=openmpt_module_ext*(*)(const void*,size_t,LogFunction,void*,ErrorFunction,
                                           void*,int*,const char**,const openmpt_module_initial_ctl*);
    using ExtDestroy=void(*)(openmpt_module_ext*);
    using ExtModule=openmpt_module*(*)(openmpt_module_ext*);
    using ExtInterface=int(*)(openmpt_module_ext*,const char*,void*,size_t);
    using Seek=double(*)(openmpt_module*,double);
    using Render=size_t(*)(openmpt_module*,int32_t,size_t,float*);
    using Count=int32_t(*)(openmpt_module*);
    using PatternIndex=int32_t(*)(openmpt_module*,int32_t);
    using PatternCommand=uint8_t(*)(openmpt_module*,int32_t,int32_t,int32_t,int);
    using Name=const char*(*)(openmpt_module*,int32_t);
    using Destroy=void(*)(openmpt_module*);
    using ReleaseString=void(*)(const char*);
    using Metadata=const char*(*)(openmpt_module*,const char*);
    using Seconds=double(*)(openmpt_module*);
    const Create create=resolve<Create>("openmpt_module_create_from_memory2");
    const ExtCreate ext_create=resolve<ExtCreate>("openmpt_module_ext_create_from_memory");
    const ExtDestroy ext_destroy=resolve<ExtDestroy>("openmpt_module_ext_destroy");
    const ExtModule ext_module=resolve<ExtModule>("openmpt_module_ext_get_module");
    const ExtInterface ext_interface=resolve<ExtInterface>("openmpt_module_ext_get_interface");
    const Seek seek=resolve<Seek>("openmpt_module_set_position_seconds");
    const Render render=resolve<Render>("openmpt_module_read_float_mono");
    const Count channels=resolve<Count>("openmpt_module_get_num_channels");
    const Count orders=resolve<Count>("openmpt_module_get_num_orders");
    const Count patterns=resolve<Count>("openmpt_module_get_num_patterns");
    const PatternIndex order_pattern=resolve<PatternIndex>("openmpt_module_get_order_pattern");
    const PatternIndex pattern_rows=resolve<PatternIndex>("openmpt_module_get_pattern_num_rows");
    const PatternCommand command=resolve<PatternCommand>("openmpt_module_get_pattern_row_channel_command");
    const Destroy destroy=resolve<Destroy>("openmpt_module_destroy");
    const ReleaseString release_string=resolve<ReleaseString>("openmpt_free_string");
    const Metadata metadata=resolve<Metadata>("openmpt_module_get_metadata");
    const Seconds seconds=resolve<Seconds>("openmpt_module_get_duration_seconds");
    const Count instruments=resolve<Count>("openmpt_module_get_num_instruments");
    const Count samples=resolve<Count>("openmpt_module_get_num_samples");
    const Name instrument_name=resolve<Name>("openmpt_module_get_instrument_name");
    const Name sample_name=resolve<Name>("openmpt_module_get_sample_name");

    OpenMpt()=default;
    OpenMpt(const OpenMpt&)=delete;
    OpenMpt& operator=(const OpenMpt&)=delete;
    ~OpenMpt(){if(library)dlclose(library);}
    bool ready() const{
        return create&&destroy&&release_string&&metadata&&seconds&&channels&&instruments&&samples&&
            instrument_name&&sample_name;
    }
    std::string take(const char* text,size_t limit) const{
        if(!text)return {};
        std::string copy(text,strnlen(text,limit));
        release_string(text);
        return copy;
    }
};

bool has_text(const std::string& text){
    return text.find_first_not_of(" \r\n\t")!=std::string::npos;
}

std::string names(const OpenMpt& api,openmpt_module* module,OpenMpt::Count count,OpenMpt::Name name){
    constexpr int max_names=256;
    std::string text;
    const int total=std::min(int(count(module)),max_names);
    for(int i=0;i<total;++i){
        const auto line=api.take(name(module,i),128);
        if(has_text(line))text+=line;
        text+='\n';
    }
    return has_text(text)?text:std::string{};
}
std::vector<unsigned char> read_module(int input){
    struct stat info{};
    if(fstat(input,&info)!=0||!S_ISREG(info.st_mode)||info.st_size<=0||
       info.st_size>64*1024*1024)return {};
    std::vector<unsigned char> bytes(size_t(info.st_size));
    for(size_t offset=0;offset<bytes.size();){
        const ssize_t got=pread(input,bytes.data()+offset,bytes.size()-offset,off_t(offset));
        if(got<0&&errno==EINTR)continue;
        if(got<=0)return {};
        offset+=size_t(got);
    }
    return bytes;
}

std::vector<int> channels_with_notes(const OpenMpt& api,openmpt_module* module,int count) {
    std::vector<int> all;
    for(int ch=0;ch<count;++ch)all.push_back(ch);
    if(!api.orders||!api.patterns||!api.order_pattern||!api.pattern_rows||!api.command)return all;
    const int orders=api.orders(module),patterns=api.patterns(module);
    if(orders<0||orders>65536||patterns<0||patterns>65536)return all;
    std::vector<bool> seen(static_cast<size_t>(patterns));
    std::array<bool,max_tracker_channels> used{};
    // Scan only ordered patterns, once each. Fall back to all channels if
    // the module is too large to check reliably within the scope startup budget.
    size_t remaining=8'000'000;
    int active=0;
    for(int order=0;order<orders;++order){
        const int pattern=api.order_pattern(module,order);
        if(pattern<0||pattern>=patterns||seen[size_t(pattern)])continue;
        seen[size_t(pattern)]=true;
        const int rows=api.pattern_rows(module,pattern);
        if(rows<0||size_t(rows)>remaining/size_t(count))return all;
        remaining-=size_t(rows)*size_t(count);
        for(int row=0;row<rows;++row){
            for(int ch=0;ch<count;++ch){
                if(used[size_t(ch)])continue;
                // Command zero reads the note. 1–120 are playable notes.
                const auto note=api.command(module,pattern,row,ch,0);
                if(note>=1&&note<=120){
                    used[size_t(ch)]=true;
                    if(++active==count)return all;
                }
            }
        }
    }
    std::vector<int> selected;
    for(int ch=0;ch<count;++ch)
        if(used[size_t(ch)])selected.push_back(ch);
    return selected;
}

constexpr size_t scope_block_frames=256;

bool write_pcm(int output,const float* samples,size_t frames) {
    const auto* data=reinterpret_cast<const char*>(samples);
    size_t remaining=frames*sizeof(float);
    while(remaining){
        const ssize_t written=write(output,data,remaining);
        if(written<0&&errno==EINTR)continue;
        if(written<=0)return false;
        data+=written;
        remaining-=size_t(written);
    }
    return true;
}

bool render_scope_channel(const OpenMpt& api,openmpt_module* module,openmpt_module_ext* ext,
                          const Interactive& controls,int channel,int channels,double start,int output) {
    for(int ch=0;ch<channels;++ch){
        if(ch!=channel&&!controls.set_channel_mute(ext,ch,1))return false;
    }
    std::array<float,scope_block_frames> mono{};
    if(start>0){
        const double at=api.seek(module,std::max(0.,start-.1));
        if(!std::isfinite(at))return false;
        auto remaining=size_t(std::clamp(start-at,0.,4.)*scope_sample_rate);
        while(remaining){
            const size_t got=api.render(module,scope_sample_rate,
                                        std::min(remaining,mono.size()),mono.data());
            if(!got)return false;
            remaining-=got;
        }
    }
    while(const auto got=api.render(module,scope_sample_rate,mono.size(),mono.data())){
        if(!write_pcm(output,mono.data(),got))return false;
    }
    return true;
}

struct ScopeWorkers {
    struct Channel {pid_t pid;int input;};
    std::vector<Channel> channels;

    ~ScopeWorkers(){
        for(const auto& worker:channels){
            if(worker.input>=0)close(worker.input);
            if(worker.pid>0)kill(worker.pid,SIGKILL);
        }
        for(const auto& worker:channels){
            if(worker.pid>0)
                while(waitpid(worker.pid,nullptr,0)<0&&errno==EINTR){}
        }
    }

    // Fill a block so reads from different pipes stay aligned on frame boundaries.
    static std::optional<size_t> read_block(Channel& worker,std::array<float,scope_block_frames>& mono) {
        if(worker.input<0)return 0;
        auto* data=reinterpret_cast<char*>(mono.data());
        size_t received=0;
        const size_t target=mono.size()*sizeof(float);
        while(received<target){
            const ssize_t got=read(worker.input,data+received,target-received);
            if(got<0&&errno==EINTR)continue;
            if(got<0)return std::nullopt;
            if(!got){
                close(worker.input);
                worker.input=-1;
                int status=0;
                pid_t done;
                do {done=waitpid(worker.pid,&status,0);} while(done<0&&errno==EINTR);
                worker.pid=-1;
                if(done<0||!WIFEXITED(status)||WEXITSTATUS(status)!=0)return std::nullopt;
                break;
            }
            received+=size_t(got);
        }
        if(received%sizeof(float))return std::nullopt;
        return received/sizeof(float);
    }
};

}

std::optional<TrackerInfo> read_tracker_info(int input){
    const OpenMpt api;
    if(!api.ready())return std::nullopt;
    const auto bytes=read_module(input);
    if(bytes.empty())return std::nullopt;
    const auto quiet=[](const char*,void*){};
    std::unique_ptr<openmpt_module,OpenMpt::Destroy> module(
        api.create(bytes.data(),bytes.size(),quiet,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr),
        api.destroy);
    if(!module)return std::nullopt;

    TrackerInfo out;
    out.channels=std::clamp(int(api.channels(module.get())),0,max_tracker_channels);
    const double duration=api.seconds(module.get());
    if(std::isfinite(duration)&&duration>0)out.duration=duration;
    out.format=api.take(api.metadata(module.get(),"type_long"),128);
    if(out.format.empty())out.format="Tracker module";

    const auto add_field=[&](const char* label,const char* key){
        const auto value=api.take(api.metadata(module.get(),key),4096);
        if(has_text(value))out.text+=std::string(label)+value+'\n';
    };
    add_field("Title: ","title");
    add_field("Artist: ","artist");
    add_field("Tracker: ","tracker");
    const auto message=api.take(api.metadata(module.get(),"message_raw"),16384);
    if(has_text(message))out.text+="\n"+message+"\n";
    const auto instruments=names(api,module.get(),api.instruments,api.instrument_name);
    const auto samples=names(api,module.get(),api.samples,api.sample_name);
    if(!instruments.empty())out.text+="\nInstruments\n"+instruments;
    if(!samples.empty()&&samples!=instruments)out.text+="\nSamples\n"+samples;
    return out;
}


bool render_tracker_scopes(int input,int count,double start){
    if(count<1||count>max_scope_channels||
       !std::isfinite(start)||start<0)return false;
    rlimit limit{};
    if(getrlimit(RLIMIT_AS,&limit)!=0)return false;
    limit.rlim_cur=std::min(limit.rlim_cur,rlim_t(768)*1024*1024);
    if(setrlimit(RLIMIT_AS,&limit)!=0)return false;

    const OpenMpt api;
    if(!api.ext_create||!api.ext_destroy||!api.ext_module||!api.ext_interface||
       !api.channels||!api.seek||!api.render)return false;
    using Module=std::unique_ptr<openmpt_module_ext,OpenMpt::ExtDestroy>;
    Module ext(nullptr,api.ext_destroy);
    {
        const auto bytes=read_module(input);
        if(bytes.empty())return false;
        const auto quiet=[](const char*,void*){};
        ext.reset(api.ext_create(bytes.data(),bytes.size(),quiet,nullptr,nullptr,nullptr,
                                 nullptr,nullptr,nullptr));
    }
    if(!ext)return false;
    Interactive controls{};
    if(!api.ext_interface(ext.get(),"interactive",&controls,sizeof controls)||
       !controls.set_channel_mute)return false;
    auto* module=api.ext_module(ext.get());
    if(!module)return false;
    const int channels=api.channels(module);
    if(channels<count||channels>max_tracker_channels)return false;

    auto selected=channels_with_notes(api,module,channels);
    const uint8_t note_channels=uint8_t(selected.size());
    // The tracker stream starts with the number of channels with notes.
    ssize_t sent;
    do {sent=write(STDOUT_FILENO,&note_channels,sizeof note_channels);} while(sent<0&&errno==EINTR);
    if(sent!=ssize_t(sizeof note_channels))return false;
    if(selected.empty())return true;
    const int visible=std::min(count,int(selected.size()));

    // This helper is single threaded. Fork after loading the module so the
    // isolated renderers share sample data through copy-on-write.
    std::signal(SIGCHLD,SIG_DFL);
    ScopeWorkers workers;
    workers.channels.reserve(size_t(visible));
    const pid_t supervisor=getpid();
    for(int column=0;column<visible;++column){
        int pipe_fds[2];
        if(pipe2(pipe_fds,O_CLOEXEC)!=0)return false;
        const pid_t child=fork();
        if(child==0){
            if(prctl(PR_SET_PDEATHSIG,SIGKILL)!=0||getppid()!=supervisor)_exit(1);
            close(pipe_fds[0]);
            close(STDOUT_FILENO);
            close(input);
            for(const auto& worker:workers.channels)close(worker.input);
            const bool ok=render_scope_channel(api,module,ext.get(),controls,selected[size_t(column)],channels,start,pipe_fds[1]);
            _exit(ok?0:1);
        }
        close(pipe_fds[1]);
        if(child<0){close(pipe_fds[0]);return false;}
        workers.channels.push_back({child,pipe_fds[0]});
    }
    ext.reset();

    std::array<float,scope_block_frames> mono{};
    std::array<float,scope_block_frames*max_scope_channels> output{};
    for(;;){
        size_t frames=0;
        for(int column=0;column<visible;++column){
            auto got=ScopeWorkers::read_block(workers.channels[size_t(column)],mono);
            if(!got)return false;
            frames=std::max(frames,*got);
            for(size_t i=0;i<mono.size();++i)
                output[i*size_t(visible)+size_t(column)]=i<*got?mono[i]:0.f;
        }
        if(!frames)return true;
        if(!write_pcm(STDOUT_FILENO,output.data(),frames*size_t(visible)))return false;
    }
}
