// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <obs.h>
#include <QWidget>
#include <QLabel>
#include <QSpinBox>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QTimer>
#include <cstring>

namespace appbridge::ratcast {
// Owns only its independent program-output encoders and Ratcast output.
// Never touches the user's streaming/recording outputs or OBS profile.
class SenderPanel final : public QWidget {
    QSpinBox *port_,*bitrate_;
    QComboBox *encoder_,*track_;
    QCheckBox* keep_;
    QPushButton *start_,*stop_;
    QLabel *status_,*stats_;
    obs_output_t* output_=nullptr;
    obs_encoder_t *video_=nullptr,*audio_=nullptr;
    bool stopping_=false;
    QString error_;
    static bool has_encoder(const char* wanted){
        const char* id=nullptr;
        for(size_t i=0;obs_enum_encoder_types(i,&id);++i)
            if(id&&!std::strcmp(id,wanted))return true;
        return false;
    }
    static bool has_output(){
        const char* id=nullptr;
        for(size_t i=0;obs_enum_output_types(i,&id);++i)
            if(id&&!std::strcmp(id,"appbridge_ratcast_output"))return true;
        return false;
    }
    void release(){
        // libobs retires the output and its callbacks before returning.
        if(output_){obs_output_release(output_);output_=nullptr;}
        if(video_){obs_encoder_release(video_);video_=nullptr;}
        if(audio_){obs_encoder_release(audio_);audio_=nullptr;}
        stopping_=false;
    }
    void fail(const QString& reason){error_=reason;release();refresh();}
    void start(){
        if(output_&&obs_output_active(output_))return;
        release();error_.clear();
        if(!has_output()||!has_encoder("ffmpeg_aac")||encoder_->currentIndex()<0){
            fail("Ratcast output or H.264/AAC encoders unavailable.");return;
        }
        obs_video_info vi{};
        auto* ai=obs_get_audio()?audio_output_get_info(obs_get_audio()):nullptr;
        if(!obs_get_video_info(&vi)||!vi.output_width||!vi.output_height||
           vi.output_width>1920||vi.output_height>1080||vi.output_width%2||vi.output_height%2||
           !ai||ai->samples_per_sec!=48000||ai->speakers!=SPEAKERS_STEREO){
            fail("Requires even program output dimensions up to 1920×1080 and 48 kHz stereo OBS audio.");return;
        }
        const auto id=encoder_->currentData().toByteArray();
        const bool nvenc=id=="obs_nvenc_h264_soft";
        auto* settings=obs_data_create();
        obs_data_set_int(settings,"bitrate",bitrate_->value());
        obs_data_set_int(settings,"keyint_sec",1);
        if(nvenc){
            obs_data_set_string(settings,"preset","p1");
            obs_data_set_string(settings,"tune","ull");
            obs_data_set_string(settings,"multipass","disabled");
            obs_data_set_bool(settings,"lookahead",false);
            obs_data_set_bool(settings,"adaptive_quantization",false);
            obs_data_set_int(settings,"bf",0);
            obs_data_set_bool(settings,"repeat_headers",true);
        }else{
            obs_data_set_string(settings,"preset","ultrafast");
            obs_data_set_string(settings,"tune","zerolatency");
        }
        video_=obs_video_encoder_create(id.constData(),"AppBridge Ratcast video",settings,nullptr);
        obs_data_release(settings);
        if(!video_){fail("Could not create the selected H.264 encoder.");return;}
        obs_encoder_set_preferred_video_format(video_,VIDEO_FORMAT_NV12);
        obs_encoder_set_video(video_,obs_get_video());
        settings=obs_data_create();
        obs_data_set_int(settings,"bitrate",96);
        audio_=obs_audio_encoder_create("ffmpeg_aac","AppBridge Ratcast audio",settings,track_->currentIndex(),nullptr);
        obs_data_release(settings);
        if(!audio_){fail("Could not create the AAC encoder.");return;}
        obs_encoder_set_audio(audio_,obs_get_audio());
        settings=obs_data_create();
        obs_data_set_int(settings,"port",port_->value());
        obs_data_set_bool(settings,"keep_available",keep_->isChecked());
        output_=obs_output_create("appbridge_ratcast_output","AppBridge Ratcast sender",settings,nullptr);
        obs_data_release(settings);
        if(!output_){fail("Could not create the Ratcast output.");return;}
        obs_output_set_video_encoder(output_,video_);
        obs_output_set_audio_encoder(output_,audio_,0);
        if(!obs_output_start(output_)){
            const auto* e=obs_output_get_last_error(output_);
            fail(e&&*e?QString::fromUtf8(e):QString("Could not start. Check the port, encoder and OBS log."));
            return;
        }
        refresh();
    }
public:
    explicit SenderPanel(QWidget* parent=nullptr):QWidget(parent){
        auto* layout=new QVBoxLayout(this);
        auto* note=new QLabel("Send the OBS program video and selected audio mix to a receiver on this computer only. Nothing starts automatically.",this);
        note->setWordWrap(true);layout->addWidget(note);
        auto* form=new QFormLayout;
        port_=new QSpinBox(this);port_->setObjectName("ratcast.port");port_->setRange(1,65535);port_->setValue(49321);
        form->addRow("Loopback port",port_);
        encoder_=new QComboBox(this);encoder_->setObjectName("ratcast.encoder");
        if(has_encoder("obs_x264"))encoder_->addItem("Software H.264 (x264)", "obs_x264");
        if(has_encoder("obs_nvenc_h264_soft"))encoder_->addItem("NVIDIA H.264 (NVENC)", "obs_nvenc_h264_soft");
        form->addRow("Encoder",encoder_);
        bitrate_=new QSpinBox(this);bitrate_->setObjectName("ratcast.bitrate");bitrate_->setRange(250,6000);bitrate_->setSingleStep(250);bitrate_->setValue(2500);bitrate_->setSuffix(" kbps");
        form->addRow("Video bitrate",bitrate_);
        track_=new QComboBox(this);track_->setObjectName("ratcast.track");
        for(int i=1;i<=6;++i)track_->addItem(QString::number(i));
        form->addRow("Audio track (AAC 96 kbps)",track_);
        layout->addLayout(form);
        keep_=new QCheckBox("Keep available after viewer leaves (one viewer)",this);keep_->setObjectName("ratcast.keep");
        layout->addWidget(keep_);
        auto* controls=new QHBoxLayout;
        start_=new QPushButton("Start sender",this);start_->setObjectName("ratcast.start");
        stop_=new QPushButton("Stop sender",this);stop_->setObjectName("ratcast.stop");
        controls->addWidget(start_);controls->addWidget(stop_);layout->addLayout(controls);
        status_=new QLabel(this);status_->setObjectName("ratcast.status");status_->setWordWrap(true);status_->setTextFormat(Qt::PlainText);layout->addWidget(status_);
        stats_=new QLabel(this);stats_->setObjectName("ratcast.stats");stats_->setTextFormat(Qt::PlainText);layout->addWidget(stats_);
        auto* help=new QLabel("Add an AppBridge Ratcast receiver source in another OBS instance using this port. Closing this window leaves an active sender running; use Stop sender to stop it.",this);
        help->setWordWrap(true);layout->addWidget(help);
        connect(start_,&QPushButton::clicked,this,[this]{start();});
        connect(stop_,&QPushButton::clicked,this,[this]{
            if(output_&&obs_output_active(output_)&&!stopping_){
                stopping_=true;obs_output_stop(output_);
            }
            refresh();
        });
        auto* timer=new QTimer(this);connect(timer,&QTimer::timeout,this,[this]{refresh();});timer->start(250);
        refresh();
    }
    ~SenderPanel() override{shutdown();}
    obs_output_t* output() const{return output_;} // borrowed on UI thread
    void shutdown(){
        if(output_&&obs_output_active(output_)&&!stopping_)obs_output_stop(output_);
        release();
    }
    void refresh(){
        const bool active=output_&&obs_output_active(output_);
        if(!active)stopping_=false;
        const bool available=has_output()&&has_encoder("ffmpeg_aac")&&encoder_->count()>0;
        start_->setEnabled(available&&!active);
        stop_->setEnabled(active&&!stopping_);
        port_->setEnabled(!active);encoder_->setEnabled(!active);bitrate_->setEnabled(!active);track_->setEnabled(!active);keep_->setEnabled(!active);
        const auto bytes=output_?obs_output_get_total_bytes(output_):0;
        const auto drops=output_?obs_output_get_frames_dropped(output_):0;
        stats_->setText(QString("Sent: %1 bytes · Dropped packets: %2").arg(qulonglong(bytes)).arg(drops));
        if(active)status_->setText(stopping_?"Stopping…":QString("Active · 127.0.0.1:%1%2").arg(port_->value()).arg(bytes?"":" · waiting for viewer / keyframe"));
        else if(!error_.isEmpty())status_->setText(error_);
        else if(output_){
            const char* err=obs_output_get_last_error(output_);
            status_->setText(err&&*err?QString("Stopped: %1").arg(QString::fromUtf8(err)):"Stopped");
        }else status_->setText(available?"Idle":"Ratcast output or H.264/AAC encoders unavailable.");
    }
};
}
