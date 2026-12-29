// Actual nested-display dock controls, with isolated libobs scene.
#include "frontend.cpp"
#include <QApplication>
#include <QTest>
#include <QElapsedTimer>
#include <obs-nix-platform.h>
#include <QJsonDocument>
#include <QJsonObject>
#include <X11/Xlib.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <QLineEdit>
#include <QFile>
#include <signal.h>
static obs_scene_t *scene=nullptr;
static obs_source_t *current(){return obs_source_get_ref(obs_scene_get_source(scene));}
struct Runtime {
    Display *display=nullptr;
    bool started=false;
    ~Runtime(){
        if(scene){
            obs_set_output_source(0,nullptr);
            obs_source_remove(obs_scene_get_source(scene));obs_scene_release(scene);scene=nullptr;
            appbridge::play::SourceRef managed(obs_get_source_by_name(appbridge::play::managed_name),obs_source_release);
            if(managed)obs_source_remove(managed.get());
        }
        if(started){while(obs_wait_for_destroy_queue()){} obs_shutdown();}
        if(display)XCloseDisplay(display);
    }
};
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s\n",#x);return 1;}}while(0)
template<class P> static bool wait_until(P pred,int ms){
    QElapsedTimer timer;timer.start();
    do{if(pred())return true;QTest::qWait(25);}while(timer.elapsed()<ms);
    return false;
}
static QPushButton *button(DisplayDock &d,const QString &name){
    for(auto *b:d.findChildren<QPushButton*>())if(b->text()==name)return b;
    return nullptr;
}
static bool label(DisplayDock &d,const QString &name){
    for(auto *l:d.findChildren<QLabel*>())if(l->text()==name)return true;
    return false;
}
struct Stats{
    std::atomic<unsigned> frames{0},visible{0},changes{0},audible{0},invalid{0},blocks{0};
    uint64_t previous=0,previous_audio=0;
};
static void video(void *p,video_data *v){
    auto &s=*static_cast<Stats*>(p);
    uint64_t h=1469598103934665603ull;bool visible=false;
    for(unsigned y=10;y<180;y+=10)for(unsigned x=10;x<320;x+=10){
        const auto *q=v->data[0]+y*v->linesize[0]+x*4;
        for(unsigned c=0;c<3;++c){h=(h^q[c])*1099511628211ull;visible|=q[c]>24;}
    }
    ++s.frames;
    if(visible){++s.visible;if(s.previous && s.previous!=h)++s.changes;s.previous=h;}
}
static void audio(void *p,size_t,audio_data *a){
    auto &s=*static_cast<Stats*>(p);++s.blocks;
    if(!a->data[0] || !a->frames || !a->timestamp || a->timestamp<=s.previous_audio){++s.invalid;return;}
    s.previous_audio=a->timestamp;
    auto *data=reinterpret_cast<const float*>(a->data[0]);float peak=0;
    for(unsigned i=0;i<a->frames*2;++i){if(!std::isfinite(data[i])){++s.invalid;return;}peak=std::max(peak,std::abs(data[i]));}
    if(peak>.002f)++s.audible;
}
static bool load(const char *p,const char *r){
    obs_module_t *m=nullptr;return obs_open_module(&m,p,r)==MODULE_SUCCESS && obs_init_module(m);
}
static void confirm(const QString &title,QMessageBox::StandardButton choice){
    QTimer::singleShot(100,[title,choice]{
        for(auto *w:QApplication::topLevelWidgets())if(auto *b=qobject_cast<QMessageBox*>(w))
            if(b->windowTitle()==title)if(auto *yes=b->button(choice))yes->click();
    });
}
struct Child:QProcess{
    ~Child(){if(state()!=NotRunning){terminate();if(!waitForFinished(3000)){kill();waitForFinished(3000);}}}
};
int main(int argc,char **argv){
    CHECK(argc>=5 && argc<=7);
    bool x11=false,channel=false;
    for(int i=5;i<argc;++i){
        if(!strcmp(argv[i],"--x11"))x11=true;
        else if(!strcmp(argv[i],"--channel"))channel=true;
        else CHECK(false);
    }
    CHECK(!appbridge::play::discover());
    XInitThreads();QApplication app(argc,argv);Runtime runtime;
    runtime.display=XOpenDisplay(nullptr);CHECK(runtime.display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(runtime.display);
    CHECK(obs_startup("en-US",nullptr,nullptr));runtime.started=true;
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;
    v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    CHECK(load(argv[1],".") && load(argv[2],argv[3]));
    scene=obs_scene_create("Nested dock qualification");CHECK(scene);
    obs_set_output_source(0,obs_scene_get_source(scene));
    DisplayDock widget(current);widget.resize(400,700);widget.show();
    const char *sourceId=channel?"appbridge_managed_channel":"appbridge_managed_display";
    CHECK(appbridge::play::registered(sourceId));
    // The durable source is created before any producer exists.
    appbridge::play::SourceRef persistent(obs_source_create(sourceId,"Persistent qualification",nullptr,nullptr),obs_source_release);
    CHECK(persistent && std::strcmp(obs_source_get_id(persistent.get()),sourceId)==0 &&
        obs_source_get_width(persistent.get())==0);
    auto *persistentItem=obs_scene_add(scene,persistent.get());CHECK(persistentItem);
    // Real libobs filter ownership, with a test-only pass-through filter.
    obs_source_info filterInfo{};
    filterInfo.id="appbridge_test_identity_filter";filterInfo.type=OBS_SOURCE_TYPE_FILTER;
    filterInfo.output_flags=OBS_SOURCE_VIDEO;
    filterInfo.get_name=[](void *){return "Identity test filter";};
    filterInfo.create=[](obs_data_t *,obs_source_t *owner)->void *{return owner;};
    filterInfo.destroy=[](void *){};
    filterInfo.video_render=[](void *p,gs_effect_t *){obs_source_skip_video_filter(static_cast<obs_source_t *>(p));};
    obs_register_source(&filterInfo);
    appbridge::play::SourceRef filter(obs_source_create_private(filterInfo.id,"Persistent filter",nullptr),obs_source_release);
    CHECK(filter);obs_source_filter_add(persistent.get(),filter.get());
    vec2 persistentPos;vec2_set(&persistentPos,17,29);obs_sceneitem_set_pos(persistentItem,&persistentPos);
    const std::string persistentUuid=obs_source_get_uuid(persistent.get());
    if(channel){
        CHECK(obs_source_get_output_flags(persistent.get()) & OBS_SOURCE_AUDIO);
        obs_source_set_audio_mixers(persistent.get(),5);
        obs_source_set_volume(persistent.get(),.7f);
    }
    auto health=[&]{
        appbridge::play::DataRef data(obs_data_create(),obs_data_release);
        calldata_t call;calldata_init(&call);
        const bool ok=proc_handler_call(obs_source_get_proc_handler(persistent.get()),"appbridge_display_health_v1",&call);
        if(ok){
            for(auto key:{"epoch","received","published","dropped","rejected","audio_blocks"})
                obs_data_set_int(data.get(),key,calldata_int(&call,key));
            obs_data_set_string(data.get(),"state",calldata_string(&call,"state"));
            obs_data_set_string(data.get(),"fence",calldata_string(&call,"fence"));
            const auto *audio=calldata_string(&call,"audio");
            if(audio)obs_data_set_string(data.get(),"audio",audio);
        }
        calldata_free(&call);return data;
    };
    CHECK(!strcmp(obs_data_get_string(health().get(),"state"),"idle"));
    auto *signal=widget.findChild<QLabel*>("appbridge.display.health");CHECK(signal);
    auto *start=button(widget,"Start display"),*stop=button(widget,"Stop owned display"),*attach=button(widget,"Attach / refresh capture");
    CHECK(start && stop && attach && start->isEnabled() && !stop->isEnabled() && !attach->isEnabled());
    QCheckBox *x11Start=nullptr,*x11Launch=nullptr;
    for(auto *b:widget.findChildren<QCheckBox*>()){
        if(b->text()=="Monitor audio on default output")b->setChecked(false);
        if(b->text()=="Enable X11 compatibility")x11Start=b;
        if(b->text()=="Launch as X11 application")x11Launch=b;
    }
    CHECK(x11Start && x11Launch);
    x11Start->setChecked(x11);
    QTest::mouseClick(start,Qt::LeftButton);
    CHECK(wait_until([&]{return label(widget,"Display ready · owned by OBS") && attach->isEnabled() && stop->isEnabled();},22000));
    auto endpoint=appbridge::play::discover();CHECK(endpoint);
    CHECK(x11Launch->isEnabled()==x11);
    x11Launch->setChecked(x11);
    QString display,authority;
    if(x11){
        QFile manifest(QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR"))+"/appbridge-play-view/display.json");
        CHECK(manifest.open(QIODevice::ReadOnly));
        auto obj=QJsonDocument::fromJson(manifest.readAll()).object();
        display=obj.value("x11_display").toString();authority=obj.value("x11_authority").toString();
        CHECK(!display.isEmpty() && display!=QString::fromLocal8Bit(qgetenv("DISPLAY")).split(".")[0]);
        CHECK(QFile::exists(authority));
        QProcess denied;auto env=QProcessEnvironment::systemEnvironment();
        env.insert("DISPLAY",display);env.insert("XAUTHORITY","/dev/null");denied.setProcessEnvironment(env);
        denied.start("/usr/bin/xdpyinfo",{});CHECK(denied.waitForFinished(5000) && denied.exitCode()!=0);
    }
    printf("NESTED_READY serial=%s sink=%s\n",endpoint->serial.c_str(),endpoint->sink.c_str());fflush(stdout);
    obs_sceneitem_t *vi=nullptr;
    if(!channel){
    QTest::mouseClick(attach,Qt::LeftButton);
    auto *item=obs_scene_find_source(scene,appbridge::play::managed_name);
    CHECK(item && appbridge::play::item_count(scene)==2);
    auto *nested=obs_scene_from_source(obs_sceneitem_get_source(item));CHECK(nested && appbridge::play::item_count(nested)==2);
    vi=obs_scene_find_source(nested,appbridge::play::video_name(*endpoint).c_str());
    auto *ai=obs_scene_find_source(nested,appbridge::play::audio_name(*endpoint).c_str());
    CHECK(vi && ai && appbridge::play::matches(obs_sceneitem_get_source(vi),*endpoint,false) && appbridge::play::matches(obs_sceneitem_get_source(ai),*endpoint,true));
    QTest::mouseClick(attach,Qt::LeftButton);CHECK(appbridge::play::item_count(scene)==2 && appbridge::play::item_count(nested)==2);
    CHECK(label(widget,"This session is already attached") && !QApplication::activeModalWidget());
    // Observe video exclusively through the persistent source; legacy audio
    // remains active to retain the existing audio qualification.
    obs_sceneitem_set_visible(vi,false);

    }
    auto *exe=widget.findChild<QLineEdit*>("appbridge.launch.executable");
    auto *arguments=widget.findChild<QLineEdit*>("appbridge.launch.arguments");
    auto *launch=button(widget,"Launch application");
    CHECK(exe && arguments && launch && launch->isEnabled());
    exe->setText("relative-not-an-executable");
    QTest::mouseClick(launch,Qt::LeftButton);
    CHECK(label(widget,"Choose an absolute path to an executable file."));
    const auto program=QDir::homePath()+"/.local/bin/appbridge";
    Child tone;tone.setProcessChannelMode(QProcess::ForwardedChannels);
    // Launch the actual GPU fixture via the dock. Record its own PID using
    // a test-owned wrapper so retirement never signals unrelated clients.
    const auto pidfile=QString::fromLocal8Bit(argv[4])+".pid";
    const auto wrapper=QString::fromLocal8Bit(argv[4])+".launch";
    QFile script(wrapper);CHECK(script.open(QIODevice::WriteOnly));
    QByteArray wrapperBody="#!/bin/sh\nprintf '%s\\n' \"$$\" > \"$1\"\nshift\n";
    if(x11)wrapperBody+="test \"$DISPLAY\" = \"$1\" && test \"$XAUTHORITY\" = \"$2\" && test -z \"$WAYLAND_DISPLAY\" || exit 42\nshift 2\n/usr/bin/xdpyinfo > \"$1\" || exit 43\nshift\nexec /usr/bin/glxgears -fullscreen\n";
    else wrapperBody+="exec /usr/bin/vkcube-wayland \"$@\"\n";
    CHECK(script.write(wrapperBody)==wrapperBody.size());
    script.close();CHECK(script.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
    const auto quote=[](const QString &value){return "\""+value+"\"";};
    const auto info=pidfile+".x11";
    exe->setText(wrapper);
    arguments->setText(quote(pidfile)+(x11?" "+quote(display)+" "+quote(authority)+" "+quote(info):" --c 1800 --width 1280 --height 720"));
    QTest::mouseClick(launch,Qt::LeftButton);
    CHECK(wait_until([&]{return QFile::exists(pidfile);},5000));
    QFile pidFile(pidfile);CHECK(pidFile.open(QIODevice::ReadOnly));
    const auto pid=pidFile.readAll().trimmed().toLongLong();CHECK(pid>1);
    const QByteArray clientName=x11?"/usr/bin/glxgears":"/usr/bin/vkcube-wayland";
    struct OwnedClient{qint64 pid;QByteArray name;~OwnedClient(){
        QFile f(QString("/proc/%1/cmdline").arg(pid));
        if(f.open(QIODevice::ReadOnly) && f.readAll().startsWith(name))::kill(pid,SIGTERM);
    }} client{pid,clientName};
    if(x11){
        CHECK(wait_until([&]{QFile f(info);return f.open(QIODevice::ReadOnly) && f.readAll().contains("1280x720 pixels");},5000));
        puts("DOCK_X11_AUTH_MODE_PASS");
    }
    puts("DOCK_LAUNCH_EXEC_PASS");fflush(stdout);
    tone.start(program,{"display-run","--","paplay",QString::fromLocal8Bit(argv[4])});
    CHECK(tone.waitForStarted(3000));
    Stats active;audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_video_callback(nullptr,video,&active);obs_add_raw_audio_callback(0,&ac,audio,&active);
    bool ok=wait_until([&]{return active.visible>=180 && active.changes>=90 && active.audible>=80;},12000);
    obs_remove_raw_video_callback(video,&active);obs_remove_raw_audio_callback(0,audio,&active);
    printf("NESTED_MEDIA frames=%u visible=%u changes=%u audible=%u invalid=%u\n",active.frames.load(),active.visible.load(),active.changes.load(),active.audible.load(),active.invalid.load());fflush(stdout);
    CHECK(ok && !active.invalid && obs_source_get_width(persistent.get())==1280);
    auto firstHealth=health();
    CHECK(!strcmp(obs_data_get_string(firstHealth.get(),"state"),"live"));
    CHECK(obs_data_get_int(firstHealth.get(),"published")>0 && obs_data_get_int(firstHealth.get(),"received")>=obs_data_get_int(firstHealth.get(),"published"));
    CHECK(!strcmp(obs_data_get_string(firstHealth.get(),"fence"),"polling"));
    if(channel){
        CHECK(obs_data_get_int(firstHealth.get(),"audio_blocks")>0);
        CHECK(!strcmp(obs_data_get_string(firstHealth.get(),"audio"),"receiving"));
        // Muting the public channel must silence the actual OBS mix, not
        // merely a label. This also detects a privately mixed audio child.
        obs_source_set_muted(persistent.get(),true);
        QTest::qWait(600);
        Stats muted;obs_add_raw_audio_callback(0,&ac,audio,&muted);
        QTest::qWait(750);obs_remove_raw_audio_callback(0,audio,&muted);
        CHECK(muted.blocks>10 && !muted.audible && !muted.invalid);
        obs_source_set_muted(persistent.get(),false);
        Stats unmuted;obs_add_raw_audio_callback(0,&ac,audio,&unmuted);
        bool audible=wait_until([&]{return unmuted.audible>=20;},3000);
        obs_remove_raw_audio_callback(0,audio,&unmuted);
        CHECK(audible && !unmuted.invalid);
    }
    CHECK(wait_until([&]{return signal->text().contains("Live") && signal->text().contains("published");},3000));
    // Stop only the test clients before confirming the owned display retirement.
    for(auto *p:{&tone})if(p->state()!=QProcess::NotRunning){p->terminate();CHECK(p->waitForFinished(3000));}
    {QFile f(QString("/proc/%1/cmdline").arg(pid));
     CHECK(f.open(QIODevice::ReadOnly) && f.readAll().startsWith(clientName));
     CHECK(::kill(pid,SIGTERM)==0);}
    confirm("Stop AppBridge display",QMessageBox::Yes);
    QTest::mouseClick(stop,Qt::LeftButton);
    CHECK(wait_until([&]{return !appbridge::play::discover() && start->isEnabled() && !stop->isEnabled() && !attach->isEnabled() && (!vi || obs_source_get_width(obs_sceneitem_get_source(vi))==0);},20000));
    QTest::qWait(500);
    Stats retired;obs_add_raw_video_callback(nullptr,video,&retired);obs_add_raw_audio_callback(0,&ac,audio,&retired);
    QTest::qWait(750);obs_remove_raw_video_callback(video,&retired);obs_remove_raw_audio_callback(0,audio,&retired);
    CHECK(retired.frames>20 && retired.blocks>10 && !retired.visible && !retired.audible && !retired.invalid);
    CHECK(!launch->isEnabled());
    if(x11)CHECK(!QFile::exists(authority));
    CHECK(wait_until([&]{return obs_source_get_width(persistent.get())==0;},3000));
    CHECK(!strcmp(obs_data_get_string(health().get(),"state"),"idle"));
    // Start a different producer, without attaching it. The exact source
    // and scene item must survive and actually deliver changing frames.
    QTest::mouseClick(start,Qt::LeftButton);
    CHECK(wait_until([&]{auto next=appbridge::play::discover();return next && next->serial!=endpoint->serial;},22000));
    const auto next=appbridge::play::discover();CHECK(next);
    printf("NESTED_READY serial=%s sink=%s\n",next->serial.c_str(),next->sink.c_str());fflush(stdout);
    Child second;second.setProcessChannelMode(QProcess::ForwardedChannels);
    QStringList args{"display-run"};
    if(x11)args<<"--x11";
    if(x11)args<<"--"<<"/usr/bin/glxgears"<<"-fullscreen";
    else args<<"--"<<"/usr/bin/vkcube-wayland"<<"--c"<<"1800"<<"--width"<<"1280"<<"--height"<<"720";
    second.start(program,args);CHECK(second.waitForStarted(3000));
    Child secondTone;
    if(channel){
        secondTone.start(program,{"display-run","--","paplay",QString::fromLocal8Bit(argv[4])});
        CHECK(secondTone.waitForStarted(3000));
    }
    Stats rebound;obs_add_raw_video_callback(nullptr,video,&rebound);
    if(channel)obs_add_raw_audio_callback(0,&ac,audio,&rebound);
    bool moved=wait_until([&]{return rebound.visible>=120 && rebound.changes>=45 && (!channel || rebound.audible>=80);},12000);
    obs_remove_raw_video_callback(video,&rebound);
    if(channel)obs_remove_raw_audio_callback(0,audio,&rebound);
    CHECK(moved && obs_source_get_width(persistent.get())==1280 && persistentUuid==obs_source_get_uuid(persistent.get()) &&
        obs_scene_find_source(scene,"Persistent qualification")==persistentItem);
    vec2 after{};obs_sceneitem_get_pos(persistentItem,&after);CHECK(after.x==17 && after.y==29);
    appbridge::play::SourceRef sameFilter(obs_source_get_filter_by_name(persistent.get(),"Persistent filter"),obs_source_release);
    CHECK(sameFilter.get()==filter.get());
    auto reboundHealth=health();
    CHECK(obs_data_get_int(reboundHealth.get(),"epoch")>obs_data_get_int(firstHealth.get(),"epoch"));
    CHECK(obs_data_get_int(reboundHealth.get(),"published")>0);
    if(channel){
        CHECK(!rebound.invalid && obs_data_get_int(reboundHealth.get(),"audio_blocks")>0);
        CHECK(obs_source_get_audio_mixers(persistent.get())==5 && std::abs(obs_source_get_volume(persistent.get())-.7f)<.001f);
        printf("PERSISTENT_CHANNEL_MEDIA visible=%u changes=%u audible=%u invalid=%u\n",rebound.visible.load(),rebound.changes.load(),rebound.audible.load(),rebound.invalid.load());
        if(secondTone.state()!=QProcess::NotRunning){secondTone.terminate();CHECK(secondTone.waitForFinished(3000));}
        puts("PERSISTENT_CHANNEL_REBIND_PASS");
    }
    puts("LIVE_SIGNAL_HEALTH_PASS");
    second.terminate();CHECK(second.waitForFinished(3000));
    confirm("Stop AppBridge display",QMessageBox::Yes);
    QTest::mouseClick(stop,Qt::LeftButton);
    CHECK(wait_until([&]{return !appbridge::play::discover() && obs_source_get_width(persistent.get())==0 && start->isEnabled();},20000));
    puts("PERSISTENT_VIDEO_REBIND_PASS");
    puts("NESTED_DOCK_PASS");return 0;
}
