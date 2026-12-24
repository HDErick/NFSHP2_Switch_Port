#include "pgo.hpp"

#ifdef HP2_PGO_GENERATE
#include <switch.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <ostream>
#include <stdexcept>
#include <system_error>

#ifndef HP2_PGO_TRAINING_TAG
#define HP2_PGO_TRAINING_TAG ""
#endif

extern "C" {
#include <gcov.h>
extern const gcov_info* const __start_hp2_gcov_info[];
extern const gcov_info* const __stop_hp2_gcov_info[];
}
#endif

namespace hp2::nx {

const char* PgoSession::BuildMode() noexcept {return HP2_SWITCH_BUILD_MODE;}

#ifdef HP2_PGO_GENERATE
namespace {

void WriteBytes(const void* data,unsigned size,void* context)
{
    std::fwrite(data,1,size,static_cast<std::FILE*>(context));
}

void WriteFilename(const char* name,void* context)
{
    __gcov_filename_to_gcfn(name,WriteBytes,context);
}

void* AllocateBytes(unsigned size,void*) {return std::malloc(size);}

void WriteReceipt(const std::filesystem::path& directory,const char* name,const std::string& details) noexcept
{
    // Training status stays visible even when frame diagnostics are compiled
    // out. The atomic .stream is authoritative if writing its receipt fails.
    try {
        if(auto* file=std::fopen((directory/name).c_str(),"wb")) {
            std::fwrite(details.data(),1,details.size(),file);std::fclose(file);
        }
    } catch(...) {}
}

void WriteProfile(const std::filesystem::path& temporary,const std::filesystem::path& destination)
{
    if(+__start_hp2_gcov_info==+__stop_hp2_gcov_info)
        throw std::runtime_error("no embedded GCC profile counters");
    auto* file=std::fopen(temporary.c_str(),"wb");
    if(!file)throw std::system_error(errno,std::generic_category(),"open profile stream");
    errno=0;
    for(auto it=+__start_hp2_gcov_info;it!=+__stop_hp2_gcov_info;++it)
        __gcov_info_to_gcda(*it,WriteFilename,WriteBytes,AllocateBytes,file);
    int error=std::ferror(file) ? (errno ? errno:EIO):0;
    if(std::fclose(file)!=0 && !error)error=errno ? errno:EIO;
    if(!error) {
        if(std::rename(temporary.c_str(),destination.c_str())==0)return;
        error=errno;
    }
    std::remove(temporary.c_str());
    throw std::system_error(error,std::generic_category(),"save profile stream");
}

}
#endif

void PgoSession::Checkpoint(bool force) noexcept
{
#ifdef HP2_PGO_GENERATE
    using Clock=std::chrono::steady_clock;
    constexpr auto period=std::chrono::seconds(20);
    const auto now=Clock::now();
    if(nextCheckpoint_==Clock::time_point{})nextCheckpoint_=now+period;
    if(!force && now<nextCheckpoint_)return;
    nextCheckpoint_=now+period;
    try {
        const auto directory=saves_/"pgo"/HP2_PGO_TRAINING_TAG;
        std::filesystem::create_directories(directory);
        if(session_.empty())
            session_=std::to_string(std::time(nullptr))+"-"+std::to_string(armGetSystemTick());
        const auto name="nfshp2-"+session_+"-"+std::to_string(++checkpoint_)+".stream";
        const auto destination=directory/name;
        log_<<"pgo.checkpoint "<<destination.string()<<std::endl;
        WriteProfile(directory/(name+".tmp"),destination);
        const std::string renderer=
#ifdef HP2_ENABLE_DEKO3D
#ifdef __SWITCH2__
            "drako3d-switch2";
#else
            "deko3d-switch1";
#endif
#else
            "vulkan";
#endif
        WriteReceipt(directory,"pgo.saved","stream="+name+"\nrenderer="+renderer+
            "\ntraining_tag="+HP2_PGO_TRAINING_TAG+
            "\ncompiler="+__VERSION__+"\nmode="+BuildMode()+"\nbytes="+
            std::to_string(std::filesystem::file_size(destination))+"\n");
        log_<<"pgo.saved "<<destination.string()<<std::endl;
    } catch(const std::exception& error) {
        WriteReceipt(saves_/"pgo"/HP2_PGO_TRAINING_TAG,"pgo.error",std::string(error.what())+"\n");
        log_<<"pgo.error "<<error.what()<<std::endl;
    }
#else
    (void)force;
#endif
}

}
