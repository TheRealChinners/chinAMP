#include "tracker_info.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <sys/resource.h>
#include <sys/stat.h>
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
    // The scopes render isolated copies of the module. Bound the total
    // memory even when an encoded module expands to much larger samples.
    rlimit limit{};
    if(getrlimit(RLIMIT_AS,&limit)!=0)return false;
    limit.rlim_cur=std::min(limit.rlim_cur,rlim_t(768)*1024*1024);
    if(setrlimit(RLIMIT_AS,&limit)!=0)return false;

    const auto bytes=read_module(input);
    if(bytes.empty())return false;
    const OpenMpt api;
    if(!api.ext_create||!api.ext_destroy||!api.ext_module||!api.ext_interface||
       !api.channels||!api.seek||!api.render)return false;
    const auto quiet=[](const char*,void*){};
    using Module=std::unique_ptr<openmpt_module_ext,OpenMpt::ExtDestroy>;
    std::vector<Module> modules;
    constexpr size_t block_frames=256;
    std::array<float,block_frames> mono{};
    for(int c=0;c<count;++c){
        Module ext(api.ext_create(bytes.data(),bytes.size(),quiet,nullptr,nullptr,nullptr,
                                  nullptr,nullptr,nullptr),api.ext_destroy);
        if(!ext)return false;
        Interactive controls{};
        if(!api.ext_interface(ext.get(),"interactive",&controls,sizeof controls)||
           !controls.set_channel_mute)return false;
        auto* module=api.ext_module(ext.get());
        if(!module)return false;
        const int channels=api.channels(module);
        if(channels<count||channels>max_tracker_channels)return false;
        for(int ch=0;ch<channels;++ch){
            if(ch!=c&&!controls.set_channel_mute(ext.get(),ch,1))return false;
        }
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
        modules.push_back(std::move(ext));
    }
    std::array<float,block_frames*max_scope_channels> output{};
    for(;;){
        size_t frames=0;
        for(int c=0;c<count;++c){
            const size_t got=api.render(api.ext_module(modules[size_t(c)].get()),
                                        scope_sample_rate,mono.size(),mono.data());
            frames=std::max(frames,got);
            for(size_t i=0;i<mono.size();++i)output[i*size_t(count)+size_t(c)]=i<got?mono[i]:0.f;
        }
        if(!frames)return true;
        const auto* data=reinterpret_cast<const char*>(output.data());
        size_t bytes_left=frames*size_t(count)*sizeof(float);
        while(bytes_left){
            const ssize_t written=write(STDOUT_FILENO,data,bytes_left);
            if(written<0&&errno==EINTR)continue;
            if(written<=0)return false;
            data+=written;
            bytes_left-=size_t(written);
        }
    }
}
