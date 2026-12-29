// SPDX-License-Identifier: GPL-3.0-or-later
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QAction>
#include <QDialog>
#include <QPointer>
#include <QVBoxLayout>
#include "sender_panel.hpp"

OBS_DECLARE_MODULE()
namespace {
QPointer<QAction> action;
QPointer<QDialog> dialog;
QPointer<appbridge::ratcast::SenderPanel> panel;
void show_sender(){
    if(!dialog){
        dialog=new QDialog(static_cast<QWidget*>(obs_frontend_get_main_window()));
        dialog->setWindowTitle("AppBridge Ratcast sender");
        auto* layout=new QVBoxLayout(dialog);
        panel=new appbridge::ratcast::SenderPanel(dialog);
        layout->addWidget(panel);
    }
    dialog->show();dialog->raise();dialog->activateWindow();
}
void event(enum obs_frontend_event type,void*){
    if(type==OBS_FRONTEND_EVENT_EXIT&&panel)panel->shutdown();
}
}
bool obs_module_load(){
    action=static_cast<QAction*>(obs_frontend_add_tools_menu_qaction("AppBridge Ratcast sender"));
    if(!action)return false;
    QObject::connect(action,&QAction::triggered,action,[]{show_sender();});
    obs_frontend_add_event_callback(event,nullptr);
    return true;
}
void obs_module_unload(){
    obs_frontend_remove_event_callback(event,nullptr);
    if(panel)panel->shutdown();
    if(dialog)delete dialog.data();
    if(action)delete action.data();
}
