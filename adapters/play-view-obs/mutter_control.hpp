#pragma once
#include "attach.hpp"
#include <string>
namespace appbridge::mutter {
using play::SourceRef;
using play::DataRef;
inline constexpr const char *source_id="appbridge_mutter_virtual_display";
inline constexpr const char *source_name="AppBridge Managed Virtual Monitor";
inline constexpr const char *tag_key="appbridge.mutter.managed.v1";
struct Managed {
    SourceRef source{nullptr,obs_source_release};
    bool conflict=false;
};
inline bool owned(obs_source_t *s){
    if(!s || obs_source_removed(s) || std::strcmp(obs_source_get_id(s),source_id)!=0)return false;
    DataRef tag(obs_source_get_private_settings(s),obs_data_release);
    return tag && obs_data_get_bool(tag.get(),tag_key);
}
inline Managed find_managed(){
    Managed result;
    obs_enum_sources([](void *p,obs_source_t *s){
        auto &r=*static_cast<Managed *>(p);
        if(!owned(s))return true;
        if(r.source){r.conflict=true;return false;}
        r.source.reset(obs_source_get_ref(s));return true;
    },&result);
    if(result.conflict)result.source.reset();
    return result;
}
struct MonitorStatus {std::string state,error;};
inline MonitorStatus read_status(obs_source_t *s){
    if(!owned(s))return {"unavailable","No managed monitor"};
    calldata_t data;calldata_init(&data);
    MonitorStatus r{"unavailable","Monitor status procedure unavailable"};
    if(proc_handler_call(obs_source_get_proc_handler(s),"monitor_status",&data)){
        const char *state=calldata_string(&data,"state"),*error=calldata_string(&data,"error");
        if(state)r={state,error?error:""};
    }
    calldata_free(&data);return r;
}
inline bool command(obs_source_t *s,const char *name){
    if(!owned(s) || (std::strcmp(name,"monitor_start") && std::strcmp(name,"monitor_stop")))return false;
    calldata_t data;calldata_init(&data);
    bool ok=proc_handler_call(obs_source_get_proc_handler(s),name,&data);
    calldata_free(&data);return ok;
}
enum class Result {added,already,conflict,unavailable,failed};
inline Result attach_managed(obs_scene_t *scene){
    if(!scene || !play::registered(source_id))return Result::unavailable;
    auto m=find_managed();
    if(m.conflict)return Result::conflict;
    if(m.source){
        auto *item=obs_scene_find_source_recursive(scene,obs_source_get_name(m.source.get()));
        if(item)return obs_sceneitem_get_source(item)==m.source.get()?Result::already:Result::conflict;
        return obs_scene_add(scene,m.source.get())?Result::added:Result::failed;
    }
    SourceRef collision(obs_get_source_by_name(source_name),obs_source_release);
    if(collision)return Result::conflict;
    SourceRef s(obs_source_create(source_id,source_name,nullptr,nullptr),obs_source_release);
    if(!s)return Result::failed;
    if(std::strcmp(obs_source_get_name(s.get()),source_name)){
        obs_source_remove(s.get());return Result::conflict;
    }
    DataRef tag(obs_source_get_private_settings(s.get()),obs_data_release);
    if(!tag){obs_source_remove(s.get());return Result::failed;}
    obs_data_set_bool(tag.get(),tag_key,true);
    if(read_status(s.get()).state!="idle" || !obs_scene_add(scene,s.get())){
        obs_source_remove(s.get());return Result::failed;
    }
    return Result::added;
}
}
