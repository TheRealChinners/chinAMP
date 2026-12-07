#include "tracker_info.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
// ABI types from the stable libopenmpt C interface. The distro supplies the library.
struct openmpt_module;
struct openmpt_module_initial_ctl;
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
    using Count=int32_t(*)(openmpt_module*);
    using Name=const char*(*)(openmpt_module*,int32_t);
    using Destroy=void(*)(openmpt_module*);
    using ReleaseString=void(*)(const char*);
    using Metadata=const char*(*)(openmpt_module*,const char*);
    using Seconds=double(*)(openmpt_module*);
    const Create create=resolve<Create>("openmpt_module_create_from_memory2");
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
        return create&&destroy&&release_string&&metadata&&seconds&&instruments&&samples&&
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
}

std::optional<TrackerInfo> read_tracker_info(int input){
    struct stat info{};
    if(fstat(input,&info)!=0||!S_ISREG(info.st_mode)||info.st_size<=0||
       info.st_size>64*1024*1024)return std::nullopt;

    const OpenMpt api;
    if(!api.ready())return std::nullopt;
    std::vector<unsigned char> bytes(size_t(info.st_size));
    for(size_t offset=0;offset<bytes.size();){
        const ssize_t got=pread(input,bytes.data()+offset,bytes.size()-offset,off_t(offset));
        if(got<0&&errno==EINTR)continue;
        if(got<=0)return std::nullopt;
        offset+=size_t(got);
    }
    const auto quiet=[](const char*,void*){};
    std::unique_ptr<openmpt_module,OpenMpt::Destroy> module(
        api.create(bytes.data(),bytes.size(),quiet,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr),
        api.destroy);
    if(!module)return std::nullopt;

    TrackerInfo out;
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
