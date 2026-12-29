// Real Qt controls and source module, isolated from OBS's full frontend.
#include "frontend.cpp"
#include <QApplication>
#include <QTest>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <graphics/vec2.h>
static obs_scene_t *scene=nullptr;
static obs_source_t *current(){return obs_source_get_ref(obs_scene_get_source(scene));}
struct Runtime {
    Display *display=nullptr;
    bool started=false;
    ~Runtime(){
        if(scene){
            obs_set_output_source(0,nullptr);
            obs_source_remove(obs_scene_get_source(scene));obs_scene_release(scene);scene=nullptr;
            while(obs_wait_for_destroy_queue()){}
        }
        if(started)obs_shutdown();
        if(display)XCloseDisplay(display);
    }
};
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s\n",#x);return 1;}}while(0)
template<class Predicate> static bool wait_until(Predicate pred,int ms){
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
struct Pixels{std::atomic<unsigned> mask{0},changes{0},visible{0},frames{0};unsigned prev=0;};
static void sample(void *p,video_data *v){
    auto &s=*static_cast<Pixels*>(p);
    ++s.frames;
    const auto *px=v->data[0]+90*v->linesize[0]+160*4;
    if(px[0]>24 || px[1]>24 || px[2]>24)++s.visible;
    const int expected[4][3]={{51,26,204},{51,204,26},{204,26,51},{26,204,230}};
    for(unsigned k=0;k<4;k++){
        bool match=true;for(unsigned i=0;i<3;i++)if(std::abs(int(px[i])-expected[k][i])>20)match=false;
        if(match){s.mask.fetch_or(1u<<k);if(s.prev && s.prev!=k+1)++s.changes;s.prev=k+1;break;}
    }
}
int main(int argc,char **argv){
    CHECK(argc==2 || argc==3);
    const bool unsupported=argc==3 && !strcmp(argv[2],"--unsupported");
    XInitThreads();QApplication app(argc,argv);Runtime runtime;
    runtime.display=XOpenDisplay(nullptr);CHECK(runtime.display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(runtime.display);
    CHECK(obs_startup("en-US",nullptr,nullptr));runtime.started=true;
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;
    v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,argv[1],".")==MODULE_SUCCESS);CHECK(obs_init_module(m));
    scene=obs_scene_create("Dock test scene");CHECK(scene);
    obs_set_output_source(0,obs_scene_get_source(scene));
    QTemporaryDir profileRoot;CHECK(profileRoot.isValid());
    CHECK(QDir().mkpath(profileRoot.path()+"/appbridge/profiles"));
    const auto marker=profileRoot.path()+"/launched.txt";
    const auto script=profileRoot.path()+"/profile-test";
    QFile executable(script);CHECK(executable.open(QIODevice::WriteOnly));
    executable.write("#!/bin/sh\nprintf '%s|%s' \"$OBS_VKCAPTURE_NAME\" \"$2\" > \"$1\"\n");
    executable.close();CHECK(executable.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
    QFile profile(profileRoot.path()+"/appbridge/profiles/test.json");CHECK(profile.open(QIODevice::WriteOnly));
    profile.write(QJsonDocument(QJsonObject{{"version",1},{"backend","gl"},{"arch","64"},
        {"capture_name","profile-test"},{"audio_name","Test audio"},{"argv",QJsonArray{script,marker,"argument with spaces"}}}).toJson());
    profile.close();
    qputenv("XDG_CONFIG_HOME",profileRoot.path().toUtf8());
    DisplayDock widget(current);widget.resize(400,650);widget.show();
    auto *profiles=widget.findChild<QComboBox*>("appbridge.profile.select");
    auto *launchProfile=widget.findChild<QPushButton*>("appbridge.profile.launch");
    CHECK(profiles && launchProfile);
    CHECK(wait_until([&]{return profiles->findData("test")>=0 && launchProfile->isEnabled();},5000));
    profiles->setCurrentIndex(profiles->findData("test"));
    QTest::mouseClick(launchProfile,Qt::LeftButton);
    CHECK(wait_until([&]{return QFile::exists(marker);},5000));
    QFile observed(marker);CHECK(observed.open(QIODevice::ReadOnly));
    CHECK(observed.readAll()=="profile-test|argument with spaces");
    puts("DIRECT_PROFILE_LAUNCH_PASS");
    observed.close();CHECK(QFile::remove(marker));
    // The CLI must revalidate a profile that changed since enumeration.
    CHECK(profile.open(QIODevice::WriteOnly|QIODevice::Truncate));
    profile.write("{invalid");profile.close();
    QTest::mouseClick(launchProfile,Qt::LeftButton);
    CHECK(wait_until([&]{return launchProfile->isEnabled();},5000));
    CHECK(!QFile::exists(marker));
    // Closing a dock while its asynchronous profile query is starting must
    // not invoke callbacks after the derived widget fields are destroyed.
    { DisplayDock closing(current); }
    puts("PROFILE_INVALID_AND_CLOSE_PASS");
    auto *backend=widget.findChild<QComboBox*>();CHECK(backend && backend->count()==2);
    auto *feedback=widget.findChild<QLabel*>("appbridge.attach.feedback");
    CHECK(feedback);
    // Routine attach feedback must not create a nested event loop.
    auto result=attach_view_to(current(),true);
    CHECK(!result.isEmpty() && !QApplication::activeModalWidget());
    CHECK(button(widget,"Start display"));
    backend->setCurrentIndex(1);
    auto *start=button(widget,"Create / start monitor"),*attach=button(widget,"Attach managed monitor to scene"),*stop=button(widget,"Retire managed monitor");
    CHECK(start && attach && stop);
    if(unsupported){
        CHECK(wait_until([&]{return label(widget,"Mutter ScreenCast service unavailable in this desktop session");},5000));
        CHECK(!start->isEnabled() && !attach->isEnabled() && !stop->isEnabled());
        CHECK(!appbridge::mutter::find_managed().source);
        backend->setCurrentIndex(0);CHECK(button(widget,"Start display")->isEnabled());
        puts("DOCK_UNSUPPORTED_PASS");return 0;
    }
    CHECK(wait_until([&]{return start->isEnabled() && attach->isEnabled();},5000));
    QTest::mouseClick(attach,Qt::LeftButton);
    auto owned=appbridge::mutter::find_managed();CHECK(owned.source);
    CHECK(appbridge::mutter::read_status(owned.source.get()).state=="idle");
    CHECK(obs_scene_find_source(scene,obs_source_get_name(owned.source.get())));
    CHECK(appbridge::play::item_count(scene)==1);
    QTest::mouseClick(attach,Qt::LeftButton);CHECK(appbridge::play::item_count(scene)==1);
    puts("SOURCE_IDLE_PASS");fflush(stdout);
    Pixels active;obs_add_raw_video_callback(nullptr,sample,&active);
    QTest::mouseClick(start,Qt::LeftButton);
    bool success=wait_until([&]{return active.mask==15 && active.changes>=30 && label(widget,"active");},14000);
    obs_remove_raw_video_callback(sample,&active);
    printf("DOCK_ACTIVE colors=%u changes=%u visible=%u\n",active.mask.load(),active.changes.load(),active.visible.load());fflush(stdout);
    CHECK(success && stop->isEnabled() && !start->isEnabled());
    // Save an ACTIVE source to exercise the exact persistence hazard:
    // the new instance must retain identity/placement, not runtime capture.
    auto *item=obs_scene_find_source(scene,obs_source_get_name(owned.source.get()));
    CHECK(item);
    vec2 pos;vec2_set(&pos,23,37);obs_sceneitem_set_pos(item,&pos);
    obs_source_set_name(owned.source.get(),"Saved managed monitor");
    const std::string uuid=obs_source_get_uuid(owned.source.get());
    appbridge::play::DataRef collection(obs_data_create(),obs_data_release);
    auto *sources=obs_save_sources();CHECK(sources);
    obs_data_set_array(collection.get(),"sources",sources);obs_data_array_release(sources);
    const auto *dir=std::getenv("PROBE_DIR");CHECK(dir);
    const std::string file=std::string(dir)+"/scene-reload.json";
    CHECK(obs_data_save_json(collection.get(),file.c_str()));
    puts("ACTIVE_SCENE_SAVED");
    backend->setCurrentIndex(0);CHECK(appbridge::mutter::read_status(owned.source.get()).state=="active");
    backend->setCurrentIndex(1);
    // Confirm only the test widget's actual modal dialog.
    QTimer::singleShot(150,[&]{
        for(auto *w:QApplication::topLevelWidgets())if(auto *b=qobject_cast<QMessageBox*>(w))
            if(b->windowTitle()=="Retire AppBridge monitor")if(auto *yes=b->button(QMessageBox::Yes))yes->click();
    });
    QTest::mouseClick(stop,Qt::LeftButton);
    CHECK(wait_until([&]{return label(widget,"idle") && start->isEnabled();},7000));
    Pixels retired;obs_add_raw_video_callback(nullptr,sample,&retired);QTest::qWait(500);obs_remove_raw_video_callback(sample,&retired);
    CHECK(retired.frames>10 && retired.visible==0 && obs_source_get_width(owned.source.get())==0);
    puts("SOURCE_STOP_BLACK_PASS");
    obs_set_output_source(0,nullptr);
    obs_source_remove(obs_scene_get_source(scene));obs_scene_release(scene);scene=nullptr;
    obs_source_remove(owned.source.get());owned.source.reset();
    while(obs_wait_for_destroy_queue()){}
    CHECK(!appbridge::mutter::find_managed().source);
    appbridge::play::DataRef restored(obs_data_create_from_json_file(file.c_str()),obs_data_release);
    CHECK(restored);
    auto *array=obs_data_get_array(restored.get(),"sources");CHECK(array);
    // Hold the loaded scene through the load callback (libobs otherwise
    // releases its temporary reference at the end of loading).
    obs_load_sources(array,[](void *,obs_source_t *source){
        if(auto *loaded=obs_scene_from_source(source))scene=obs_scene_get_ref(loaded);
    },nullptr);
    obs_data_array_release(array);
    CHECK(scene);
    obs_set_output_source(0,obs_scene_get_source(scene));
    auto loaded=appbridge::mutter::find_managed();
    CHECK(loaded.source && !loaded.conflict && uuid==obs_source_get_uuid(loaded.source.get()));
    CHECK(std::string(obs_source_get_name(loaded.source.get()))=="Saved managed monitor");
    CHECK(appbridge::mutter::read_status(loaded.source.get()).state=="idle");
    CHECK(obs_source_get_width(loaded.source.get())==0);
    auto *restored_item=obs_scene_find_source(scene,"Saved managed monitor");CHECK(restored_item);
    vec2 actual;obs_sceneitem_get_pos(restored_item,&actual);CHECK(actual.x==23 && actual.y==37);
    QTest::qWait(1500);
    CHECK(appbridge::mutter::read_status(loaded.source.get()).state=="idle");
    CHECK(label(widget,"idle") && start->isEnabled());
    QTest::mouseClick(attach,Qt::LeftButton);CHECK(appbridge::play::item_count(scene)==1);
    CHECK(obs_scene_find_source(scene,"Saved managed monitor")==restored_item);
    CHECK(appbridge::mutter::read_status(loaded.source.get()).state=="idle");
    puts("SCENE_RELOAD_IDLE_PASS");
    puts("SOURCE_DESTROY_PASS");puts("DOCK_WIDGET_PASS");return 0;
}
