#pragma once
#include "attach.hpp"

namespace appbridge::play {
inline constexpr const char *managed_name="AppBridge Managed Play View";
inline constexpr const char *owner_key="appbridge.play_view.managed.v1";
inline unsigned item_count(obs_scene_t *scene){
    unsigned n=0;
    obs_scene_enum_items(scene,[](obs_scene_t*,obs_sceneitem_t*,void *p){++*static_cast<unsigned*>(p);return true;},&n);
    return n;
}
inline Attach attach_reusable(obs_scene_t *outer,const Endpoint &e){
    if(!outer || !parse_endpoint(e.serial+"\n"+e.sink+"\n"))return Attach::unavailable;
    SourceRef owner(obs_get_source_by_name(managed_name),obs_source_release);
    if(!owner){
        using SceneRef=std::unique_ptr<obs_scene_t,decltype(&obs_scene_release)>;
        SceneRef nested(obs_scene_create(managed_name),obs_scene_release);
        if(!nested)return Attach::failed;
        auto *source=obs_scene_get_source(nested.get());
        if(std::strcmp(obs_source_get_name(source),managed_name)!=0){
            obs_source_remove(source);return Attach::conflict;
        }
        auto result=attach(nested.get(),e);
        if(result!=Attach::added){obs_source_remove(source);return result;}
        DataRef tag(obs_source_get_private_settings(source),obs_data_release);
        obs_data_set_bool(tag.get(),owner_key,true);
        obs_data_set_string(tag.get(),"appbridge.serial",e.serial.c_str());
        obs_data_set_string(tag.get(),"appbridge.sink",e.sink.c_str());
        obs_data_set_bool(tag.get(),"appbridge.native_fence",e.native_fence);
        if(!obs_scene_add(outer,source)){obs_source_remove(source);return Attach::failed;}
        return Attach::added;
    }
    auto *nested=obs_scene_from_source(owner.get());
    if(!nested || nested==outer)return Attach::conflict;
    auto *outer_item=obs_scene_find_source(outer,managed_name);
    if(!outer_item || obs_sceneitem_get_source(outer_item)!=owner.get())return Attach::conflict;
    DataRef tag(obs_source_get_private_settings(owner.get()),obs_data_release);
    if(!obs_data_get_bool(tag.get(),owner_key))return Attach::conflict;
    auto old=parse_endpoint(std::string(obs_data_get_string(tag.get(),"appbridge.serial"))+"\n"+obs_data_get_string(tag.get(),"appbridge.sink")+"\n");
    if(!old || item_count(nested)!=2)return Attach::conflict;
    old->native_fence=obs_data_get_bool(tag.get(),"appbridge.native_fence");
    auto *oldv=obs_scene_find_source(nested,video_name(*old).c_str());
    auto *olda=obs_scene_find_source(nested,audio_name(*old).c_str());
    if(!oldv || !olda || !matches(obs_sceneitem_get_source(oldv),*old,false) || !matches(obs_sceneitem_get_source(olda),*old,true))return Attach::conflict;
    if(old->serial==e.serial && old->sink==e.sink)return old->native_fence==e.native_fence?Attach::already:Attach::conflict;
    // Never replace an active old endpoint. Only a retired video source can be refreshed.
    if(obs_source_get_width(obs_sceneitem_get_source(oldv))!=0 || old->sink==e.sink)return Attach::conflict;
    // Refuse filters attached directly to managed children; outer scene filters survive.
    auto has_filters=[](obs_source_t *s){
        bool result=false;
        obs_source_enum_filters(s,[](obs_source_t*,obs_source_t*,void *p){*static_cast<bool*>(p)=true;},&result);
        return result;
    };
    if(has_filters(obs_sceneitem_get_source(oldv)) || has_filters(obs_sceneitem_get_source(olda)))return Attach::conflict;
    auto result=attach(nested,e);
    if(result!=Attach::added)return result;
    obs_sceneitem_remove(oldv);
    obs_sceneitem_remove(olda);
    obs_data_set_string(tag.get(),"appbridge.serial",e.serial.c_str());
    obs_data_set_string(tag.get(),"appbridge.sink",e.sink.c_str());
    obs_data_set_bool(tag.get(),"appbridge.native_fence",e.native_fence);
    return Attach::refreshed;
}
}
