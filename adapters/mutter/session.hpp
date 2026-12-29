// Own exactly one Mutter ScreenCast session on a private bus connection.
// All calls and callbacks run on the source worker, never on the OBS UI.
#pragma once
#include <gio/gio.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

class MutterSession {
    GMainContext *context=nullptr;
    GDBusConnection *bus=nullptr;
    std::string owner,session,stream;
    guint subscription=0,owner_subscription=0;
    uint32_t node=UINT32_MAX;
    bool duplicate=false,owner_gone=false;
    static constexpr const char *service="org.gnome.Mutter.ScreenCast";
    static constexpr const char *path="/org/gnome/Mutter/ScreenCast";
    GVariant *call(const char *dest,const char *object,const char *iface,const char *method,
                   GVariant *args,const GVariantType *reply){
        GError *err=nullptr;
        auto *r=g_dbus_connection_call_sync(bus,dest,object,iface,method,args,reply,
            G_DBUS_CALL_FLAGS_NO_AUTO_START,3000,nullptr,&err);
        if(err){error=err->message;g_error_free(err);}
        return r;
    }
    static void added(GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar*,GVariant *v,gpointer p){
        auto &s=*static_cast<MutterSession*>(p);
        if(!g_variant_is_of_type(v,G_VARIANT_TYPE("(u)"))){s.duplicate=true;return;}
        if(s.node!=UINT32_MAX){s.duplicate=true;return;}
        g_variant_get(v,"(u)",&s.node);
    }
    static void owner_changed(GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar*,GVariant *v,gpointer p){
        auto &s=*static_cast<MutterSession*>(p);
        const gchar *name=nullptr,*old_owner=nullptr,*new_owner=nullptr;
        if(g_variant_is_of_type(v,G_VARIANT_TYPE("(sss)"))){
            g_variant_get(v,"(&s&s&s)",&name,&old_owner,&new_owner);
            if(s.owner==old_owner && s.owner!=new_owner)s.owner_gone=true;
        }
    }
public:
    std::string error;
    MutterSession()=default;
    MutterSession(const MutterSession&)=delete;
    MutterSession& operator=(const MutterSession&)=delete;
    bool start(const std::atomic<bool> &stop,uint32_t &target){
        context=g_main_context_new();g_main_context_push_thread_default(context);
        GError *err=nullptr;
        // No shared GIO bus singleton: connection death must retire only our session.
        gchar *address=g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION,nullptr,&err);
        if(address){
            bus=g_dbus_connection_new_for_address_sync(address,
                GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT|G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
                nullptr,nullptr,&err);
            g_free(address);
        }
        if(err){error=err->message;g_error_free(err);}
        if(!bus)return false;
        g_dbus_connection_set_exit_on_close(bus,FALSE);
        auto *r=call("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","GetNameOwner",
                    g_variant_new("(s)",service),G_VARIANT_TYPE("(s)"));
        if(!r){error="Mutter ScreenCast unavailable in this desktop session: "+error;return false;}
        const gchar *str=nullptr;g_variant_get(r,"(&s)",&str);owner=str;g_variant_unref(r);
        owner_subscription=g_dbus_connection_signal_subscribe(bus,"org.freedesktop.DBus","org.freedesktop.DBus",
            "NameOwnerChanged","/org/freedesktop/DBus",service,G_DBUS_SIGNAL_FLAGS_NONE,owner_changed,this,nullptr);
        if(stop)return false;
        GVariantBuilder options;g_variant_builder_init(&options,G_VARIANT_TYPE("a{sv}"));
        r=call(owner.c_str(),path,service,"CreateSession",g_variant_new("(a{sv})",&options),G_VARIANT_TYPE("(o)"));
        if(!r)return false;
        g_variant_get(r,"(&o)",&str);session=str;g_variant_unref(r);
        if(stop)return false;
        g_variant_builder_init(&options,G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&options,"{sv}","cursor-mode",g_variant_new_uint32(0));
        r=call(owner.c_str(),session.c_str(),"org.gnome.Mutter.ScreenCast.Session","RecordVirtual",
                    g_variant_new("(a{sv})",&options),G_VARIANT_TYPE("(o)"));
        if(!r)return false;
        g_variant_get(r,"(&o)",&str);stream=str;g_variant_unref(r);
        subscription=g_dbus_connection_signal_subscribe(bus,owner.c_str(),"org.gnome.Mutter.ScreenCast.Stream",
            "PipeWireStreamAdded",stream.c_str(),nullptr,G_DBUS_SIGNAL_FLAGS_NONE,added,this,nullptr);
        if(stop)return false;
        r=call(owner.c_str(),session.c_str(),"org.gnome.Mutter.ScreenCast.Session","Start",nullptr,G_VARIANT_TYPE("()"));
        if(!r)return false;
        g_variant_unref(r);
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(6);
        while(!stop && alive() && node==UINT32_MAX && std::chrono::steady_clock::now()<deadline){
            pump();g_usleep(10000);
        }
        if(stop || !alive() || node==UINT32_MAX || node==0){error="No unique compositor stream";return false;}
        target=node;return true;
    }
    void pump(){while(context && g_main_context_pending(context))g_main_context_iteration(context,FALSE);}
    bool alive()const{return bus && !g_dbus_connection_is_closed(bus) && !duplicate && !owner_gone;}
    ~MutterSession(){
        if(bus){
            if(subscription)g_dbus_connection_signal_unsubscribe(bus,subscription);
            if(owner_subscription)g_dbus_connection_signal_unsubscribe(bus,owner_subscription);
            if(!session.empty() && !owner_gone && !g_dbus_connection_is_closed(bus)){
                auto *r=call(owner.c_str(),session.c_str(),"org.gnome.Mutter.ScreenCast.Session","Stop",nullptr,G_VARIANT_TYPE("()"));
                if(r)g_variant_unref(r);
                else blog(LOG_WARNING,"[appbridge-mutter] Session Stop: %s",error.c_str());
            }
            g_dbus_connection_close_sync(bus,nullptr,nullptr);
            g_object_unref(bus);
        }
        if(context){g_main_context_pop_thread_default(context);g_main_context_unref(context);}
    }
};
