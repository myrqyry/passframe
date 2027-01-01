#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QMessageBox>
#include <QProcess>
#include <QPointer>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QCheckBox>
#include <QTimer>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QComboBox>
#include <QJsonDocument>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <vector>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include "mutter_control.hpp"
#include "reuse.hpp"
#include "signal_strip.hpp"
OBS_DECLARE_MODULE()
static int managed=1;
static QString attach_view_to(obs_source_t *current,bool reusable){
    using namespace appbridge::play;
    SourceRef scene(current,obs_source_release);
    const auto endpoint=discover();
    if(!endpoint)return "No active Play View session. Start a display or launch Play View first.";
    auto *target=scene?obs_scene_from_source(scene.get()):nullptr;
    const auto r=reusable?attach_reusable(target,*endpoint):attach(target,*endpoint);
    switch(r){
    case Attach::added: return "Capture added · waiting for signal";
    case Attach::refreshed: return "Capture refreshed · scene placement preserved";
    case Attach::already: return "This session is already attached";
    case Attach::conflict: return "Capture conflict · existing sources unchanged";
    default: return "Could not attach · select a scene and load the capture modules";
    }
}
static void attach_view(void *reusable);
// OBS owns only the controller that it starts. External sessions are
// discoverable/attachable but never stopped by this widget.
class DisplayDock final : public QWidget {
public:
    explicit DisplayDock(obs_source_t *(*current_scene)()=obs_frontend_get_current_scene):currentScene(current_scene){
        auto *layout=new QVBoxLayout(this);
        backend=new QComboBox(this);
        backend->addItem("Nested display (X11 / Wayland)");
        backend->addItem("Desktop virtual monitor (Mutter)");
        layout->addWidget(backend);
        status=new QLabel("No active nested display",this);
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        layout->addWidget(status);
        displayHealth=new QLabel("No display signal",this);
        displayHealth->setObjectName("appbridge.display.health");
        displayHealth->setTextFormat(Qt::PlainText);displayHealth->setWordWrap(true);
        layout->addWidget(displayHealth);
        signalStrip=new appbridge::play::SignalStrip(this);
        layout->addWidget(signalStrip);
        note=new QLabel("Independent nested display in a separate window. Not an OS monitor. Select an executable below after starting the display.",this);
        note->setWordWrap(true);layout->addWidget(note);
        monitor=new QCheckBox("Monitor audio on default output",this);
        monitor->setChecked(true);layout->addWidget(monitor);
        x11=new QCheckBox("Enable X11 compatibility",this);
        x11->setToolTip("Start a private authenticated XWayland server for X11 applications");
        layout->addWidget(x11);
        startButton=new QPushButton("Start display",this);
        stopButton=new QPushButton("Stop owned display",this);
        attachButton=new QPushButton("Attach / refresh capture",this);
        layout->addWidget(startButton);layout->addWidget(stopButton);layout->addWidget(attachButton);
        attachFeedback=new QLabel(this);
        attachFeedback->setObjectName("appbridge.attach.feedback");
        attachFeedback->setTextFormat(Qt::PlainText);attachFeedback->setWordWrap(true);
        layout->addWidget(attachFeedback);
        auto *profileTitle=new QLabel("Saved direct-capture profiles",this);
        layout->addWidget(profileTitle);
        auto *profileRow=new QHBoxLayout;
        profileSelect=new QComboBox(this);
        profileSelect->setObjectName("appbridge.profile.select");
        profileSelect->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        profileSelect->setMinimumContentsLength(10);
        auto *reload=new QPushButton("Refresh",this);
        profileRow->addWidget(profileSelect,1);profileRow->addWidget(reload);
        layout->addLayout(profileRow);
        profileLaunch=new QPushButton("Launch saved profile",this);
        profileLaunch->setObjectName("appbridge.profile.launch");
        profileLaunch->setEnabled(false);
        layout->addWidget(profileLaunch);
        profileFeedback=new QLabel("Profiles launch directly, not inside the nested display.",this);
        profileFeedback->setTextFormat(Qt::PlainText);profileFeedback->setWordWrap(true);
        layout->addWidget(profileFeedback);
        profileProcess=new QProcess(this);
        profileProcess->setProcessChannelMode(QProcess::SeparateChannels);
        connect(reload,&QPushButton::clicked,this,[this]{refreshProfiles();});
        connect(profileSelect,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{updateProfileControls();});
        connect(profileLaunch,&QPushButton::clicked,this,[this]{launchProfile();});
        connect(profileProcess,&QProcess::readyReadStandardOutput,this,[this]{
            profileOutput+=profileProcess->readAllStandardOutput();
            if(profileOutput.size()>65536){profileOverflow=true;profileOutput.clear();profileProcess->kill();}
        });
        connect(profileProcess,&QProcess::readyReadStandardError,this,[this]{
            profileError=(profileError+profileProcess->readAllStandardError()).right(1024);
        });
        connect(profileProcess,&QProcess::errorOccurred,this,[this](QProcess::ProcessError err){
            if(err==QProcess::FailedToStart){profileFeedback->setText("Could not start AppBridge launcher");updateProfileControls();}
        });
        connect(profileProcess,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus how){
            profileOutput+=profileProcess->readAllStandardOutput();
            if(profileOverflow || profileOutput.size()>65536 || code!=0 || how!=QProcess::NormalExit){
                profileFeedback->setText("Could not read or validate profile. "+QString::fromUtf8(profileError.right(300)));
                updateProfileControls();return;
            }
            if(profileMode==ProfileMode::List){
                const auto data=QJsonDocument::fromJson(profileOutput);
                if(!data.isArray()){profileFeedback->setText("Invalid profile list from launcher");updateProfileControls();return;}
                const auto previous=profileSelect->currentData().toString();
                QSignalBlocker guard(profileSelect);
                profileSelect->clear();
                for(const auto &entry:data.array()){
                    const auto id=entry.toString();
                    if(validProfileId(id) && profileSelect->findData(id)<0)profileSelect->addItem(id,id);
                }
                profileSelect->setCurrentIndex(qMax(0,profileSelect->findData(previous)));
                profileFeedback->setText(profileSelect->count()?"Choose a profile to launch with direct capture.":"No saved direct-capture profiles. Create one with appbridge profile add.");
            }else{
                // The CLI checks the saved profile again when launching.
                if(QProcess::startDetached(launcherPath(),{"profile","run",pendingProfile}))
                    profileFeedback->setText("Launch requested · "+pendingProfile);
                else profileFeedback->setText("Could not start saved profile");
            }
            updateProfileControls();
        });
        auto *profileDeadline=new QTimer(profileProcess);profileDeadline->setSingleShot(true);
        profileDeadline->setInterval(5000);
        connect(profileProcess,&QProcess::started,profileDeadline,qOverload<>(&QTimer::start));
        connect(profileProcess,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),profileDeadline,&QTimer::stop);
        connect(profileDeadline,&QTimer::timeout,profileProcess,&QProcess::kill);
        refreshProfiles();
        launcher=new QWidget(this);auto *launchLayout=new QVBoxLayout(launcher);
        launchLayout->setContentsMargins(0,0,0,0);
        auto *fileRow=new QHBoxLayout;
        executable=new QLineEdit(launcher);
        executable->setObjectName("appbridge.launch.executable");
        executable->setPlaceholderText("Executable / AppImage");
        auto *browse=new QPushButton("Browse…",launcher);
        fileRow->addWidget(executable);fileRow->addWidget(browse);launchLayout->addLayout(fileRow);
        arguments=new QLineEdit(launcher);arguments->setObjectName("appbridge.launch.arguments");
        arguments->setPlaceholderText("Arguments (optional)");
        launchLayout->addWidget(arguments);
        launchX11=new QCheckBox("Launch as X11 application",launcher);
        launchLayout->addWidget(launchX11);
        launchButton=new QPushButton("Launch application",launcher);launchLayout->addWidget(launchButton);
        launchStatus=new QLabel(launcher);launchStatus->setWordWrap(true);launchStatus->setTextFormat(Qt::PlainText);
        launchLayout->addWidget(launchStatus);layout->addWidget(launcher);layout->addStretch();
        connect(browse,&QPushButton::clicked,this,[this]{
            const auto file=QFileDialog::getOpenFileName(this,"Select executable",QDir::homePath());
            if(!file.isEmpty())executable->setText(file);
        });
        connect(launchButton,&QPushButton::clicked,this,[this]{launchApplication();});
        process=new QProcess(this);
        process->setProcessChannelMode(QProcess::MergedChannels);
        connect(process,&QProcess::readyRead,this,[this]{
            const auto bytes=process->readAll();
            // Keep only a bounded diagnostic tail; detailed logs belong to the controller.
            tail=(tail+bytes).right(4096);
        });
        connect(process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){error=process->errorString();refresh();});
        connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus how){
            if(code!=0 || how!=QProcess::NormalExit)error=QString("Display controller exited (%1). %2").arg(code).arg(QString::fromUtf8(tail.right(500)));
            refresh();
        });
        connect(startButton,&QPushButton::clicked,this,[this]{
            if(backend->currentIndex()==1){
                if(!mutterAvailable())return;
                if(attachMutter()){
                    auto managed=appbridge::mutter::find_managed();
                    if(!appbridge::mutter::command(managed.source.get(),"monitor_start"))
                        mutterError="Could not request monitor creation";
                }
                refresh();return;
            }
            if(process->state()!=QProcess::NotRunning || appbridge::play::discover())return;
            const auto program=launcherPath();
            if(program.isEmpty()){error="AppBridge launcher not found";refresh();return;}
            error.clear();tail.clear();
            QStringList args{"display","--owner-stdin"};
            if(monitor->isChecked())args<< "--monitor" << "default";
            if(x11->isChecked())args << "--x11";
            process->start(program,args);refresh();
        });
        connect(stopButton,&QPushButton::clicked,this,[this]{
            if(backend->currentIndex()==1){
                auto managed=appbridge::mutter::find_managed();
                if(managed.source && QMessageBox::question(this,"Retire AppBridge monitor",
                    "Save or move applications on the virtual monitor first. Retire this monitor?")==QMessageBox::Yes)
                    appbridge::mutter::command(managed.source.get(),"monitor_stop");
                refresh();return;
            }
            if(process->state()!=QProcess::NotRunning &&
                QMessageBox::question(this,"Stop AppBridge display","Close or save any applications on the nested display first. Stop the display now?")==QMessageBox::Yes){
                process->closeWriteChannel();refresh();
            }
        });
        connect(attachButton,&QPushButton::clicked,this,[this]{
            if(backend->currentIndex()==1){attachMutter();refresh();}
            else reportAttach(attach_view_to(currentScene(),true));
        });
        connect(backend,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refresh();});
        auto *busTimer=new QTimer(this);
        connect(busTimer,&QTimer::timeout,this,[this]{queryMutter();});
        busTimer->start(2500);queryMutter();
        auto *timer=new QTimer(this);
        connect(timer,&QTimer::timeout,this,[this]{refresh();});
        timer->start(500);refresh();
    }
    void reportAttach(const QString &message){attachFeedback->setText(message);}
    void shutdown(){
        // Only the tagged dock-owned monitor is eligible for this request.
        auto monitor=appbridge::mutter::find_managed();
        if(monitor.source)appbridge::mutter::command(monitor.source.get(),"monitor_stop");
        if(process->state()==QProcess::NotRunning)return;
        process->closeWriteChannel();
        if(!process->waitForFinished(12000)){
            process->terminate();
            process->waitForFinished(10000);
        }
    }
    ~DisplayDock() override {
        // The child QProcess may otherwise emit into already-destroyed
        // derived fields when QObject tears it down.
        profileProcess->disconnect(this);
        if(profileProcess->state()!=QProcess::NotRunning){
            profileProcess->kill();profileProcess->waitForFinished(1000);
        }
        process->disconnect(this);
        shutdown();
    }
private:
    obs_source_t *(*currentScene)();
    QProcess *process;
    enum class ProfileMode {List,Validate};
    ProfileMode profileMode=ProfileMode::List;
    QProcess *profileProcess;
    QComboBox *profileSelect;
    QPushButton *profileLaunch;
    QLabel *profileFeedback;
    QByteArray profileOutput,profileError;
    bool profileOverflow=false;
    QString pendingProfile;
    static bool validProfileId(const QString &id){
        static const QRegularExpression expression("^[A-Za-z0-9_-]{1,47}$");
        return expression.match(id).hasMatch();
    }
    void updateProfileControls(){
        const bool idle=profileProcess->state()==QProcess::NotRunning;
        profileSelect->setEnabled(idle);
        profileLaunch->setEnabled(idle && validProfileId(profileSelect->currentData().toString()));
    }
    void runProfileCommand(ProfileMode mode,const QStringList &args){
        if(profileProcess->state()!=QProcess::NotRunning)return;
        const auto program=launcherPath();
        if(program.isEmpty()){profileFeedback->setText("AppBridge launcher not found");return;}
        profileMode=mode;profileOutput.clear();profileError.clear();profileOverflow=false;
        profileProcess->start(program,args);
        updateProfileControls();
    }
    void refreshProfiles(){
        runProfileCommand(ProfileMode::List,{"profile","list"});
    }
    void launchProfile(){
        const auto id=profileSelect->currentData().toString();
        if(!validProfileId(id))return;
        pendingProfile=id;
        profileFeedback->setText("Checking saved profile…");
        runProfileCommand(ProfileMode::Validate,{"profile","run",id,"--dry-run"});
    }
    QLabel *status,*note,*attachFeedback,*displayHealth;
    appbridge::play::SignalStrip *signalStrip;
    QComboBox *backend;
    QCheckBox *monitor,*x11;
    QPushButton *startButton,*stopButton,*attachButton;
    QWidget *launcher;
    QLineEdit *executable,*arguments;
    QCheckBox *launchX11;
    QPushButton *launchButton;
    QLabel *launchStatus;
    static QString launcherPath(){
        auto path=QStandardPaths::findExecutable("appbridge");
        if(path.isEmpty()){
            const auto candidate=QDir::homePath()+"/.local/bin/appbridge";
            if(QFileInfo(candidate).isExecutable())path=candidate;
        }
        return path;
    }
    void launchApplication(){
        if(backend->currentIndex()!=0 || process->state()!=QProcess::Running || !appbridge::play::discover()){
            launchStatus->setText("Start an owned nested display first.");return;
        }
        const QFileInfo file(executable->text().trimmed());
        if(!file.isAbsolute() || !file.isFile() || !file.isExecutable()){
            launchStatus->setText("Choose an absolute path to an executable file.");return;
        }
        const auto program=launcherPath();
        if(program.isEmpty()){launchStatus->setText("AppBridge launcher not found.");return;}
        QStringList args{"display-run"};
        if(launchX11->isChecked())args<<"--x11";
        args<<"--"<<file.absoluteFilePath();
        args.append(QProcess::splitCommand(arguments->text()));
        // The CLI validates the exact live private endpoint again before exec.
        // Detach deliberately: closing the dock must not kill user applications.
        if(QProcess::startDetached(program,args))
            launchStatus->setText("Launch requested. The application must support the selected display backend.");
        else launchStatus->setText("Could not start the launcher.");
    }
    QByteArray tail;
    QString error,mutterError;
    bool servicePresent=false,serviceChecked=false,queryPending=false;
    bool mutterAvailable()const{
        return serviceChecked && servicePresent && appbridge::play::registered(appbridge::mutter::source_id);
    }
    void queryMutter(){
        if(queryPending)return;
        queryPending=true;
        auto message=QDBusMessage::createMethodCall("org.freedesktop.DBus","/org/freedesktop/DBus",
                                                   "org.freedesktop.DBus","NameHasOwner");
        message << QString("org.gnome.Mutter.ScreenCast");
        auto *watcher=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message,1500),this);
        connect(watcher,&QDBusPendingCallWatcher::finished,this,[this](QDBusPendingCallWatcher *w){
            QDBusPendingReply<bool> r=*w;
            servicePresent=!r.isError() && r.value();
            serviceChecked=true;queryPending=false;w->deleteLater();refresh();
        });
    }
    bool attachMutter(){
        if(!mutterAvailable())return false;
        appbridge::play::SourceRef scene(currentScene(),obs_source_release);
        using appbridge::mutter::Result;
        const auto result=appbridge::mutter::attach_managed(scene?obs_scene_from_source(scene.get()):nullptr);
        if(result==Result::added || result==Result::already){mutterError.clear();return true;}
        mutterError=result==Result::conflict?"Managed monitor conflict; existing sources unchanged":
            result==Result::unavailable?"Select a scene and load the Mutter source module":"Could not attach managed monitor";
        return false;
    }
    static bool collectDisplay(obs_scene_t *,obs_sceneitem_t *item,void *opaque){
        if(!obs_sceneitem_visible(item))return true;
        auto *source=obs_sceneitem_get_source(item);
        if(!source || !obs_source_enabled(source))return true;
        const auto *id=obs_source_get_id(source);
        auto &sources=*static_cast<std::vector<appbridge::play::SourceRef> *>(opaque);
        if(id && (!strcmp(id,"appbridge_managed_display") || !strcmp(id,"appbridge_managed_channel") || !strcmp(id,appbridge::play::video_id))){
            sources.emplace_back(obs_source_get_ref(source),obs_source_release);
        }else if(auto *nested=obs_scene_from_source(source)){
            appbridge::play::DataRef tag(obs_source_get_private_settings(source),obs_data_release);
            // Only descend into our managed pair; never traverse arbitrary
            // user scene graphs (which can be large or cyclic).
            if(obs_data_get_bool(tag.get(),appbridge::play::owner_key))
                obs_scene_enum_items(nested,[](obs_scene_t *,obs_sceneitem_t *child,void *ctx){
                    auto *s=obs_sceneitem_get_source(child);
                    if(obs_sceneitem_visible(child) && s && obs_source_enabled(s) && obs_source_get_id(s) &&
                        !strcmp(obs_source_get_id(s),appbridge::play::video_id))
                        static_cast<std::vector<appbridge::play::SourceRef> *>(ctx)->emplace_back(obs_source_get_ref(s),obs_source_release);
                    return true;
                },opaque);
        }
        return true;
    }
    void refreshHealth(){
        if(!isVisible())return;
        if(backend->currentIndex()!=0){
            displayHealth->setText("Display transport telemetry unavailable for this backend");
            signalStrip->pushStatus(appbridge::play::SignalState::Unavailable);
            return;
        }
        appbridge::play::SourceRef scene(currentScene(),obs_source_release);
        auto *target=scene?obs_scene_from_source(scene.get()):nullptr;
        std::vector<appbridge::play::SourceRef> sources;
        if(target)obs_scene_enum_items(target,collectDisplay,&sources);
        if(sources.size()!=1 || !sources.front()){
            displayHealth->setText(sources.empty()?"No visible AppBridge display source":"Multiple visible display sources · select one for unambiguous health");
            signalStrip->pushStatus(sources.empty()?appbridge::play::SignalState::NoSource:appbridge::play::SignalState::Ambiguous);
            return;
        }
        calldata_t data;calldata_init(&data);
        if(proc_handler_call(obs_source_get_proc_handler(sources.front().get()),"appbridge_display_health_v1",&data)){
            const auto safe_sv=[](const char *s)->std::string_view{return s?std::string_view(s):std::string_view{};};
            const auto stateSv=safe_sv(calldata_string(&data,"state"));
            const auto fenceSv=safe_sv(calldata_string(&data,"fence"));
            const auto audioSv=safe_sv(calldata_string(&data,"audio"));
            const auto uuidSv=safe_sv(obs_source_get_uuid(sources.front().get()));
            auto state=QString::fromUtf8(stateSv.data(),static_cast<qsizetype>(stateSv.size()));
            if(!state.isEmpty())state[0]=state[0].toUpper();
            auto message=QString("%1 · %2 · %3 published · %4 dropped · %5 rejected · %6 fallbacks")
                .arg(state,QString::fromUtf8(fenceSv.data(),static_cast<qsizetype>(fenceSv.size())))
                .arg(calldata_int(&data,"published")).arg(calldata_int(&data,"dropped")).arg(calldata_int(&data,"rejected")).arg(calldata_int(&data,"fallbacks"));
            const auto audio=QString::fromUtf8(audioSv.data(),static_cast<qsizetype>(audioSv.size()));
            if(!audio.isEmpty() && audio!="not-configured")message+=" · Audio: "+audio;
            displayHealth->setText(message);
            signalStrip->pushSample({
                uuidSv,
                calldata_int(&data,"epoch"),
                0, // populated from steady_clock inside SignalStrip
                appbridge::play::parse_signal_state(stateSv),
                appbridge::play::parse_fence_kind(fenceSv),
                appbridge::play::parse_audio_kind(audioSv),
                calldata_int(&data,"received"),
                calldata_int(&data,"published"),
                calldata_int(&data,"dropped"),
                calldata_int(&data,"rejected"),
                calldata_int(&data,"fallbacks"),
                calldata_int(&data,"audio_blocks")
            });
        }else{
            displayHealth->setText("Display health unavailable · update display module");
            signalStrip->pushStatus(appbridge::play::SignalState::Unavailable);
        }
        calldata_free(&data);
    }
    void refresh(){
        refreshHealth();
        if(backend->currentIndex()==1){
            auto m=appbridge::mutter::find_managed();
            const auto r=m.source?appbridge::mutter::read_status(m.source.get()):appbridge::mutter::MonitorStatus{"idle",""};
            const bool available=mutterAvailable();
            const bool running=r.state=="active" || r.state=="starting" || r.state=="stopping";
            note->setText("Creates a real compositor monitor on a compatible Mutter session. Video only; audio remains separate. Starting attaches the managed source to the current scene.");
            monitor->setVisible(false);x11->setVisible(false);launcher->setVisible(false);
            startButton->setText("Create / start monitor");
            stopButton->setText("Retire managed monitor");
            attachButton->setText("Attach managed monitor to scene");
            startButton->setEnabled(available && !m.conflict && !running && (r.state=="idle" || r.state=="failed"));
            stopButton->setEnabled(m.source && (r.state=="active" || r.state=="starting"));
            attachButton->setEnabled(available && !m.conflict);
            if(m.conflict)status->setText("Multiple managed monitors; automatic control disabled");
            else if(running)status->setText(QString::fromStdString(r.state));
            else if(!appbridge::play::registered(appbridge::mutter::source_id))status->setText("Mutter source module not loaded");
            else if(!serviceChecked)status->setText("Checking compositor capability…");
            else if(!servicePresent)status->setText("Mutter ScreenCast service unavailable in this desktop session");
            else if(!mutterError.isEmpty())status->setText(mutterError);
            else status->setText(QString::fromStdString(r.state+(r.error.empty()?"":": "+r.error)));
            return;
        }
        monitor->setVisible(true);x11->setVisible(true);launcher->setVisible(true);
        note->setText("Independent nested display in a separate window. Not an OS monitor. Select an executable below after starting the display.");
        startButton->setText("Start display");stopButton->setText("Stop owned display");attachButton->setText("Attach / refresh capture");
        const auto active=appbridge::play::discover();
        const bool owned=process->state()!=QProcess::NotRunning;
        startButton->setEnabled(!active && !owned);
        stopButton->setEnabled(owned);
        monitor->setEnabled(!owned && !active);
        x11->setEnabled(!owned && !active);
        attachButton->setEnabled(bool(active));
        launchButton->setEnabled(bool(active) && process->state()==QProcess::Running);
        launchX11->setEnabled(x11->isChecked());
        if(!x11->isChecked())launchX11->setChecked(false);
        if(active)status->setText(owned?"Display ready · owned by OBS":"External display session ready");
        else if(owned)status->setText("Starting / stopping display…");
        else status->setText(error.isEmpty()?"No active nested display":error);
    }
};
static QPointer<DisplayDock> dock;
static void attach_view(void *reusable){
    auto message=attach_view_to(obs_frontend_get_current_scene(),reusable!=nullptr);
    blog(LOG_INFO,"[appbridge] %s",message.toUtf8().constData());
    if(dock)dock->reportAttach(message);
}
static void frontend_event(enum obs_frontend_event event,void *){
    if(event==OBS_FRONTEND_EVENT_EXIT && dock)dock->shutdown();
}
bool obs_module_load(){
    obs_frontend_add_tools_menu_item("Attach AppBridge Play View",attach_view,nullptr);
    obs_frontend_add_tools_menu_item("Attach or Refresh Managed Play View",attach_view,&managed);
    dock=new DisplayDock;
    if(!obs_frontend_add_dock_by_id("appbridge.virtual-display","AppBridge Display",dock.data())){
        delete dock.data();dock=nullptr;
        blog(LOG_WARNING,"[appbridge] Could not register display dock");
    }
    obs_frontend_add_event_callback(frontend_event,nullptr);
    return true;
}
void obs_module_unload(){
    obs_frontend_remove_event_callback(frontend_event,nullptr);
    if(dock){dock->shutdown();obs_frontend_remove_dock("appbridge.virtual-display");}
}
