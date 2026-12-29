// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only plugin: loaded only into the isolated full OBS process.
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QSpinBox>
#include <QPushButton>
#include <QLabel>
#include <QTimer>
#include <QPointer>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
OBS_DECLARE_MODULE()
namespace {
#define CHECK(x) do {if(!(x)){blog(LOG_ERROR,"RATCAST_DESKTOP_FAIL %s",#x);std::exit(1);}}while(0)
QPointer<QWidget> main_window;
QPointer<QDialog> dialog;
QPointer<QAction> action;
QPointer<QTimer> timer;
int step=0,ticks=0;
using Output=std::unique_ptr<obs_output_t,decltype(&obs_output_release)>;
Output sender(){return Output(obs_get_output_by_name("AppBridge Ratcast sender"),obs_output_release);}
void tick(){
    CHECK(++ticks<100);
    if(step==0){
        for(auto* a:main_window->findChildren<QAction*>())
            if(a->text()=="AppBridge Ratcast sender"){action=a;break;}
        CHECK(action);
        CHECK(!sender());
        action->trigger();
        for(auto* d:main_window->findChildren<QDialog*>())
            if(d->windowTitle()=="AppBridge Ratcast sender"){dialog=d;break;}
        CHECK(dialog&&dialog->isVisible());
        auto* port=dialog->findChild<QSpinBox*>("ratcast.port");
        auto* start=dialog->findChild<QPushButton*>("ratcast.start");
        CHECK(port&&start&&start->isEnabled());
        const int number=std::atoi(std::getenv("APPBRIDGE_DESKTOP_PORT"));
        port->setValue(number);
        // Deliberately reserve this test-only loopback TCP port.
        int occupied=socket(AF_INET,SOCK_STREAM,0);CHECK(occupied>=0);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        addr.sin_port=htons(number);
        CHECK(bind(occupied,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0);
        CHECK(listen(occupied,1)==0);
        start->click();
        auto* status=dialog->findChild<QLabel*>("ratcast.status");CHECK(status);
        CHECK(!sender()&&start->isEnabled()&&port->isEnabled());
        CHECK(status->text().contains("Ratcast node startup failed"));
        close(occupied);
        blog(LOG_INFO,"RATCAST_DESKTOP occupied_port_error=1");
        start->click();
        auto out=sender();CHECK(out&&obs_output_active(out.get()));
        blog(LOG_INFO,"RATCAST_DESKTOP menu_started=1");
        ++step;return;
    }
    if(step==1){
        auto out=sender();CHECK(out&&obs_output_active(out.get()));
        dialog->close();CHECK(!dialog->isVisible()&&obs_output_active(out.get()));
        action->trigger();CHECK(dialog->isVisible()&&obs_output_active(out.get()));
        auto* stop=dialog->findChild<QPushButton*>("ratcast.stop");CHECK(stop&&stop->isEnabled());
        stop->click();
        blog(LOG_INFO,"RATCAST_DESKTOP hide_reopen_active=1");
        ++step;return;
    }
    if(step==2){
        auto out=sender();
        if(out&&obs_output_active(out.get()))return;
        auto* start=dialog->findChild<QPushButton*>("ratcast.start");
        if(!start->isEnabled())return;
        start->click();
        // Release the old stopped reference before checking the replacement.
        out.reset();out=sender();
        CHECK(out&&obs_output_active(out.get()));
        CHECK(obs_output_get_total_bytes(out.get())==0);
        blog(LOG_INFO,"RATCAST_DESKTOP restarted=1 exit_with_active_sender=1");
        ++step;timer->stop();out.reset();
        main_window->close();
    }
}
void event(enum obs_frontend_event e,void*){
    if(e==OBS_FRONTEND_EVENT_FINISHED_LOADING){
        main_window=static_cast<QWidget*>(obs_frontend_get_main_window());CHECK(main_window);
        timer=new QTimer(main_window);
        QObject::connect(timer,&QTimer::timeout,timer,[]{tick();});timer->start(250);
    }else if(e==OBS_FRONTEND_EVENT_EXIT){
        CHECK(step==3);
        if(timer)timer->stop();
        blog(LOG_INFO,"RATCAST_DESKTOP exit_event=1");
    }
}
}
bool obs_module_load(){
    if(!std::getenv("APPBRIDGE_DESKTOP_PORT"))return false;
    obs_frontend_add_event_callback(event,nullptr);return true;
}
void obs_module_unload(){
    if(timer)delete timer.data();
}
