// Private diagnostic encoders. The payload is marker metadata, never media.
// Only registered in the standalone capture test process.
struct ProbePayload {
    uint32_t id=0;
    int64_t offset_ns=0;
};
struct ProbeEncoder {
    Samples samples;
    ProbePayload payload;
    unsigned calls=0;
    bool video=false;
};
static const char *probe_name(void*) { return "AppBridge marker diagnostics"; }
static void *probe_create(obs_data_t*,obs_encoder_t*) {
    auto *p=new ProbeEncoder;
    p->samples.encoded=true;
    return p;
}
static void probe_destroy(void *opaque){
    auto *p=static_cast<ProbeEncoder*>(opaque);
    printf("PROBE_ENCODER type=%s calls=%u video_ids=%zu audio_ids=%zu\n",p->video?"video":"audio",p->calls,p->samples.video_ids.size(),p->samples.audio_ids.size());
    delete p;
}
static size_t probe_frame_size(void*){return 960;}
static void probe_video_info(void*,video_scale_info *v){v->format=VIDEO_FORMAT_BGRA;v->width=320;v->height=240;v->range=VIDEO_RANGE_FULL;v->colorspace=VIDEO_CS_709;}
static void probe_audio_info(void*,audio_convert_info *a){a->format=AUDIO_FORMAT_FLOAT;a->samples_per_sec=48000;a->speakers=SPEAKERS_STEREO;}
static bool probe_encode(void *opaque,encoder_frame *f,encoder_packet *packet,bool *received,bool video){
    auto &p=*static_cast<ProbeEncoder*>(opaque);
    ++p.calls;p.video=video;
    // The local probe clock is PTS + one second to avoid zero sentinel.
    uint64_t ts=1000000000ull+uint64_t(f->pts)*1000000000ull/(video?60:48000);
    auto &ids=video?p.samples.video_ids:p.samples.audio_ids;
    auto before=ids.size();
    if(video){
        video_data v{};v.data[0]=f->data[0];v.linesize[0]=f->linesize[0];v.timestamp=ts;
        video_cb(&p.samples,&v);
    }else{
        audio_data a{};a.data[0]=f->data[0];a.frames=f->frames;a.timestamp=ts;
        audio_cb(&p.samples,0,&a);
    }
    p.payload={};
    if(ids.size()>before){
        p.payload.id=ids.back().first;
        p.payload.offset_ns=int64_t(ids.back().second)-int64_t(ts);
    }
    packet->data=reinterpret_cast<uint8_t*>(&p.payload);
    packet->size=sizeof(p.payload);
    packet->pts=packet->dts=f->pts;
    // Fixed-rate diagnostic contract. OBS 32.0.1 supplies a zero numerator
    // for the audio probe; do not propagate that to its interleaver.
    packet->timebase_num=1;packet->timebase_den=video?60:48000;
    packet->type=video?OBS_ENCODER_VIDEO:OBS_ENCODER_AUDIO;
    packet->keyframe=video;
    *received=true;
    return true;
}
static bool probe_video(void *p,encoder_frame *f,encoder_packet *pkt,bool *r){return probe_encode(p,f,pkt,r,true);}
static bool probe_audio(void *p,encoder_frame *f,encoder_packet *pkt,bool *r){return probe_encode(p,f,pkt,r,false);}
struct ProbeOutput {
    obs_output_t *output;
    std::vector<std::pair<unsigned,int64_t>> video,audio;
    unsigned packets=0;
    bool invalid=false;
    unsigned bad=0,video_packets=0,audio_packets=0;
};
// One diagnostic output per standalone process. Instance state is not
// obs_output_get_type_data(), which returns registered type metadata.
static ProbeOutput *probe_instance=nullptr;
static void *probe_output_create(obs_data_t*,obs_output_t *o){
    if(probe_instance)return nullptr;
    return probe_instance=new ProbeOutput{o};
}
static void probe_output_destroy(void *p){
    probe_instance=nullptr;
    delete static_cast<ProbeOutput*>(p);
}
static bool probe_output_start(void *p){
    auto *o=static_cast<ProbeOutput*>(p)->output;
    return obs_output_can_begin_data_capture(o,0)&&obs_output_initialize_encoders(o,0)&&obs_output_begin_data_capture(o,0);
}
static void probe_output_stop(void *p,uint64_t){obs_output_end_data_capture(static_cast<ProbeOutput*>(p)->output);}
static void probe_packet(void *opaque,encoder_packet *pkt){
    auto &p=*static_cast<ProbeOutput*>(opaque);
    if(!pkt || pkt->size!=sizeof(ProbePayload) || pkt->timebase_num<=0 || pkt->timebase_den<=0){
        if(!p.bad++ && pkt) fprintf(stderr,"INVALID_PACKET type=%d size=%zu timebase=%d/%d pts=%lld\n",pkt->type,pkt->size,pkt->timebase_num,pkt->timebase_den,(long long)pkt->pts);
        p.invalid=true;return;
    }
    if(pkt->type==OBS_ENCODER_VIDEO)++p.video_packets;else ++p.audio_packets;
    ++p.packets;
    ProbePayload m{};memcpy(&m,pkt->data,sizeof(m));
    if(!m.id)return;
    if(m.id>8){p.invalid=true;return;}
    auto ns=int64_t(std::llround((long double)pkt->pts*pkt->timebase_num*1000000000.0L/pkt->timebase_den))+m.offset_ns;
    (pkt->type==OBS_ENCODER_VIDEO?p.video:p.audio).emplace_back(m.id,ns);
}
static void register_probes(){
    obs_encoder_info v{};v.id="appbridge_diag_video";v.type=OBS_ENCODER_VIDEO;v.codec="appbridge_diag";
    v.get_name=probe_name;v.create=probe_create;v.destroy=probe_destroy;v.encode=probe_video;v.get_video_info=probe_video_info;
    obs_register_encoder(&v);
    obs_encoder_info a{};a.id="appbridge_diag_audio";a.type=OBS_ENCODER_AUDIO;a.codec="appbridge_diag";
    a.get_name=probe_name;a.create=probe_create;a.destroy=probe_destroy;a.encode=probe_audio;a.get_audio_info=probe_audio_info;a.get_frame_size=probe_frame_size;
    obs_register_encoder(&a);
    obs_output_info o{};o.id="appbridge_diag_output";o.flags=OBS_OUTPUT_AV|OBS_OUTPUT_ENCODED;
    o.get_name=probe_name;o.create=probe_output_create;o.destroy=probe_output_destroy;o.start=probe_output_start;o.stop=probe_output_stop;o.encoded_packet=probe_packet;
    o.encoded_video_codecs=o.encoded_audio_codecs="appbridge_diag";obs_register_output(&o);
}
