#pragma once
#include "discovery.hpp"
#include <obs.h>
#include <cstring>
#include <memory>

namespace appbridge::play {
using SourceRef=std::unique_ptr<obs_source_t,decltype(&obs_source_release)>;
using DataRef=std::unique_ptr<obs_data_t,decltype(&obs_data_release)>;
inline constexpr const char *video_id="appbridge_virtual_display";
inline constexpr const char *audio_id="pipewire_audio_output_capture";
inline std::string video_name(const Endpoint &e){return "AppBridge Play View ("+e.sink.substr(e.sink.size()-16)+")";}
inline std::string audio_name(const Endpoint &e){return "AppBridge Play Audio ("+e.sink.substr(e.sink.size()-16)+")";}
inline bool registered(const char *type){
    const char *id=nullptr;
    for(size_t i=0;obs_enum_input_types(i,&id);++i)if(id && std::strcmp(type,id)==0)return true;
    return false;
}
inline bool matches(obs_source_t *s,const Endpoint &e,bool audio){
    if(!s || std::strcmp(obs_source_get_id(s),audio?audio_id:video_id)!=0)return false;
    DataRef data(obs_source_get_settings(s),obs_data_release);
    if(audio)return e.sink==obs_data_get_string(data.get(),"TargetName") && obs_data_get_int(data.get(),"TargetId")==0;
    return e.serial==obs_data_get_string(data.get(),"serial") && obs_data_get_bool(data.get(),"diagnostic_vulkan") &&
        obs_data_get_bool(data.get(),"diagnostic_native_fence")==e.native_fence;
}
enum class Attach { added, already, unavailable, conflict, failed, refreshed };
inline Attach attach(obs_scene_t *scene,const Endpoint &e){
    if(!scene || !parse_endpoint(e.serial+"\n"+e.sink+"\n") || !registered(video_id) || !registered(audio_id))return Attach::unavailable;
    const auto vn=video_name(e),an=audio_name(e);
    SourceRef oldv(obs_get_source_by_name(vn.c_str()),obs_source_release),olda(obs_get_source_by_name(an.c_str()),obs_source_release);
    if(oldv || olda){
        if(matches(oldv.get(),e,false) && matches(olda.get(),e,true) &&
           obs_scene_find_source(scene,vn.c_str()) && obs_scene_find_source(scene,an.c_str()))return Attach::already;
        return Attach::conflict; // Never modify or remove an existing source.
    }
    DataRef v(obs_data_create(),obs_data_release),a(obs_data_create(),obs_data_release);
    obs_data_set_string(v.get(),"serial",e.serial.c_str());
    obs_data_set_bool(v.get(),"diagnostic_vulkan",true);
    obs_data_set_bool(v.get(),"diagnostic_native_fence",e.native_fence);
    obs_data_set_string(a.get(),"TargetName",e.sink.c_str());
    obs_data_set_int(a.get(),"TargetId",0);
    SourceRef vs(obs_source_create(video_id,vn.c_str(),v.get(),nullptr),obs_source_release);
    SourceRef as(obs_source_create(audio_id,an.c_str(),a.get(),nullptr),obs_source_release);
    if(!matches(vs.get(),e,false) || !matches(as.get(),e,true))return Attach::failed;
    // The managed launcher already supplies optional physical monitoring.
    obs_source_set_monitoring_type(as.get(),OBS_MONITORING_TYPE_NONE);
    auto *vi=obs_scene_add(scene,vs.get());
    if(!vi)return Attach::failed;
    auto *ai=obs_scene_add(scene,as.get());
    if(!ai){obs_sceneitem_remove(vi);return Attach::failed;}
    return Attach::added;
}
}
