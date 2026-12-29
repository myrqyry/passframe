#pragma once
// Private receiver qualification only. Never run CPU readback in provider.
#include "gpu_frame_v1.h"
#include <graphics/vec4.h>
#include <vector>
#include <cstring>
#ifdef APPBRIDGE_TEST_FRAMEBRIDGE
#include "frame-capture.hpp"
#include <mutex>
#endif
static void check_gpu_exchange(obs_source_t *source){
    synapse_gpu_frame_provider_v1 provider{sizeof(provider),SYNAPSE_GPU_FRAME_ABI_V1,nullptr,nullptr};
    calldata_t args;uint8_t storage[128];
    calldata_init_fixed(&args,storage,sizeof(storage));
    calldata_set_ptr(&args,"provider",&provider);
    CHECK(proc_handler_call(obs_source_get_proc_handler(source),SYNAPSE_GPU_FRAME_PROC_V1,&args));
    CHECK(provider.visit && provider.context);
    auto rejected=[](void*,const synapse_gpu_frame_v1*)->int{CHECK(false);return 1;};
    CHECK(!provider.visit(provider.context,rejected,nullptr));
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    uint64_t previous=0;
    unsigned compared=0;
    while(compared<4 && std::chrono::steady_clock::now()<deadline){
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        obs_enter_graphics();
        if(obs_source_get_width(source)!=1280 || obs_source_get_height(source)!=720){
            obs_leave_graphics();continue;
        }
        constexpr uint32_t w=1280,h=720;
        auto *target=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
        auto *reference=gs_stagesurface_create(w,h,GS_RGBA);
        auto *borrowed=gs_stagesurface_create(w,h,GS_RGBA);
        CHECK(target && reference && borrowed && gs_texrender_begin(target,w,h));
        vec4 bg;vec4_zero(&bg);gs_clear(GS_CLEAR_COLOR,&bg,0,0);
        gs_ortho(0,float(w),0,float(h),-100,100);
        gs_set_viewport(0,0,int(w),int(h));
        gs_blend_state_push();gs_blend_function(GS_BLEND_ONE,GS_BLEND_ZERO);
        obs_source_video_render(source);
        gs_blend_state_pop();gs_texrender_end(target);
        gs_stage_texture(reference,gs_texrender_get_texture(target));
        struct Sample {gs_stagesurf_t *stage;uint64_t last,sequence=0;};
        Sample sample{borrowed,previous};
        const int ok=provider.visit(provider.context,[](void *p,const synapse_gpu_frame_v1 *frame)->int{
            auto &s=*static_cast<Sample*>(p);
            if(!frame || frame->sequence<=s.last)return 0;
            CHECK(frame->abi==SYNAPSE_GPU_FRAME_ABI_V1 && frame->size==sizeof(*frame));
            CHECK(frame->published_ns && frame->published_ns<=os_gettime_ns());
            CHECK(frame->width==1280 && frame->height==720 && frame->texture);
            gs_stage_texture(s.stage,frame->texture);
            s.sequence=frame->sequence;return 1;
        },&sample);
        if(ok){
            CHECK(sample.sequence>previous);
            // Explicitly allowed only in this test, outside provider callback.
            uint8_t *ap=nullptr,*bp=nullptr;uint32_t pitch_a=0,pitch_b=0;
            CHECK(gs_stagesurface_map(borrowed,&ap,&pitch_a));
            CHECK(gs_stagesurface_map(reference,&bp,&pitch_b));
            bool visible=false;
            for(uint32_t y=0;y<h;++y){
                CHECK(std::memcmp(ap+y*pitch_a,bp+y*pitch_b,w*4)==0);
                for(uint32_t x=0;x<w;++x){
                    auto *pixel=ap+y*pitch_a+x*4;
                    visible|=pixel[0]>24 || pixel[1]>24 || pixel[2]>24;
                }
            }
            gs_stagesurface_unmap(reference);gs_stagesurface_unmap(borrowed);
            if(visible){previous=sample.sequence;++compared;}
        }
        gs_stagesurface_destroy(reference);gs_stagesurface_destroy(borrowed);gs_texrender_destroy(target);
        obs_leave_graphics();
    }
    CHECK(compared==4);
    printf("GPU_EXCHANGE exact_rgba_frames=%u last_sequence=%llu\n",compared,(unsigned long long)previous);
#ifdef APPBRIDGE_TEST_FRAMEBRIDGE
    FrameCapture capture;
    capture.set_source_name(obs_source_get_name(source));
    capture.set_capture_size(1280,720);
    std::puts("GPU_EXCHANGE_FRAMEBRIDGE_BEGIN");
    for(unsigned i=0;i<4;++i)capture.tick();
    std::vector<uint8_t> bytes;uint32_t w=0,h=0;
    CHECK(capture.get_buffer(bytes,w,h)&&w==1280&&h==720&&bytes.size()==size_t(w)*h*4);
    bool visible=false;
    for(size_t i=0;i<bytes.size();i+=4)
        visible|=bytes[i]>24||bytes[i+1]>24||bytes[i+2]>24;
    CHECK(visible);
    std::puts("GPU_EXCHANGE_FRAMEBRIDGE_NATIVE_END");
    capture.set_capture_size(320,180);
    for(unsigned i=0;i<4;++i)capture.tick();
    CHECK(capture.get_buffer(bytes,w,h)&&w==320&&h==180&&bytes.size()==size_t(w)*h*4);
    std::puts("GPU_EXCHANGE_FRAMEBRIDGE_RESIZED_END");
    capture.destroy_graphics();
#endif
}


#ifdef APPBRIDGE_TEST_FRAMEBRIDGE
static void check_gpu_fanout(obs_source_t *source,const char *mode){
    CHECK(!std::strcmp(mode,"shared")||!std::strcmp(mode,"fallback"));
    FrameCapture a,b;
    for(auto *f:{&a,&b}){
        f->set_source_name(obs_source_get_name(source));f->set_capture_size(1280,720);
    }
    const auto ready=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while(obs_source_get_width(source)!=1280 && std::chrono::steady_clock::now()<ready)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(obs_source_get_width(source)==1280 && obs_source_get_height(source)==720);
    std::printf("GPU_FANOUT mode=%s\n",mode);
    uint64_t last_a=0,last_b=0;
    unsigned va=0,vb=0,ca=0,cb=0;
    auto sample=[](FrameCapture &f,uint64_t &last,unsigned &visible,unsigned &changes){
        uint32_t w=0,h=0;
        if(!f.get_size(w,h)||w!=1280||h!=720)return false;
        uint64_t hash=1469598103934665603ull;bool nonblack=false;
        for(int y:{120,360,600})for(int x:{100,320,640,960,1180}){
            uint8_t r=0,g=0,b=0,a=0;
            if(!f.get_pixel(x,y,r,g,b,a))return false;
            for(uint8_t c:{r,g,b,a})hash=(hash^c)*1099511628211ull;
            nonblack|=r>24||g>24||b>24;
        }
        if(nonblack){++visible;if(last&&last!=hash)++changes;last=hash;}
        return nonblack;
    };
    const bool readers=getenv("APPBRIDGE_PROFILE_READERS")!=nullptr;
    struct ReaderStats {unsigned complete=0,invalid=0;uint64_t ns=0;};
    ReaderStats ra,rb;
    auto query=[](FrameCapture &f,ReaderStats &stats){
        std::vector<uint8_t> reference(1280*720*4,0),buffer;
        auto next=std::chrono::steady_clock::now();
        for(unsigned i=0;i<180;++i){
            uint8_t r=0,g=0,b=0;uint32_t w=0,h=0;
            const auto start=os_gettime_ns();
            if(f.get_buffer(buffer,w,h)){
                if(w!=1280||h!=720||buffer.size()!=size_t(w)*h*4)++stats.invalid;
                else if(f.avg_color(0,0,1280,720,r,g,b)){
                    const float mae=f.compare_region_mae(0,0,1280,720,reference.data(),1280,720);
                    if(mae<0||mae>1)++stats.invalid;else ++stats.complete;
                }
            }
            stats.ns+=os_gettime_ns()-start;
            next+=std::chrono::microseconds(33333);std::this_thread::sleep_until(next);
        }
    };
    std::thread reader_a,reader_b;
    if(readers){
        reader_a=std::thread(query,std::ref(a),std::ref(ra));
        reader_b=std::thread(query,std::ref(b),std::ref(rb));
    }
    auto next=std::chrono::steady_clock::now();
    for(unsigned i=1;i<=180;++i){
        // Alternate order to avoid assigning all first/second-map effects
        // to one instance. Identical schedule and workloads in both modes.
        auto start=os_gettime_ns();uint64_t an=0,bn=0;
        if(i%2){a.tick();an=os_gettime_ns()-start;start=os_gettime_ns();b.tick();bn=os_gettime_ns()-start;}
        else {b.tick();bn=os_gettime_ns()-start;start=os_gettime_ns();a.tick();an=os_gettime_ns()-start;}
        const bool av=sample(a,last_a,va,ca),bv=sample(b,last_b,vb,cb);
        std::printf("GPU_FANOUT_TICK %u %llu %llu %u %u\n",i,(unsigned long long)an,(unsigned long long)bn,unsigned(av),unsigned(bv));
        next+=std::chrono::microseconds(33333);std::this_thread::sleep_until(next);
    }
    if(readers){
        reader_a.join();reader_b.join();
        CHECK(ra.complete>=170&&rb.complete>=170&&!ra.invalid&&!rb.invalid);
        std::printf("GPU_FANOUT_READERS a=%u b=%u invalid=%u wall_ns=%llu\n",
            ra.complete,rb.complete,ra.invalid+rb.invalid,(unsigned long long)(ra.ns+rb.ns));
    }
    a.destroy_graphics();b.destroy_graphics();
    std::printf("GPU_FANOUT_RESULT visible_a=%u visible_b=%u changes_a=%u changes_b=%u\n",va,vb,ca,cb);
}
#endif

#ifdef APPBRIDGE_TEST_FRAMEBRIDGE
// UI tasks are drained by the private receiver, never the real OBS UI.
static std::mutex hyper_ui_mutex;
static std::vector<std::pair<obs_task_t,void*>> hyper_ui_tasks;
static void hyper_queue_ui(obs_task_t task,void *param,bool wait){
    if(wait){task(param);return;}
    std::lock_guard<std::mutex> lock(hyper_ui_mutex);
    hyper_ui_tasks.emplace_back(task,param);
}
static void hyper_drain_ui(){
    std::vector<std::pair<obs_task_t,void*>> tasks;
    {std::lock_guard<std::mutex> lock(hyper_ui_mutex);tasks.swap(hyper_ui_tasks);}
    for(auto &task:tasks)task.first(task.second);
}
static void check_hyper_pair(obs_source_t *source,obs_source_t *filter){
    FrameCapture f;
    f.set_source_name(obs_source_get_name(source));f.set_capture_size(1280,720);
    std::puts("HYPER_PAIR_BEGIN");
    obs_source_filter_add(source,filter);
    auto sample=[&](bool red){
        uint32_t w=0,h=0;
        if(!f.get_size(w,h)||w!=1280||h!=720)return false;
        for(int y:{120,360,600})for(int x:{100,320,640,960,1180}){
            uint8_t r=0,g=0,b=0,a=0;
            if(!f.get_pixel(x,y,r,g,b,a)||a<250||b>30)return false;
            if(red?(r<150||g>30):(g<150||r>30))return false;
        }
        return true;
    };
    unsigned red=0,green=0;
    for(unsigned i=0;i<48;++i){
        hyper_drain_ui();f.tick();red+=sample(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    CHECK(red>=4);
    std::printf("HYPER_PAIR_FILTERED red=%u\n",red);
    obs_source_filter_remove(source,filter);
    std::puts("HYPER_PAIR_REMOVED");
    for(unsigned i=0;i<12;++i){
        hyper_drain_ui();f.tick();green+=sample(false);
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    CHECK(green>=3);
    std::printf("HYPER_PAIR_RESTORED green=%u\n",green);
    f.destroy_graphics();
    std::puts("HYPER_PAIR_END");
}
static void check_full_chain(obs_source_t *source,obs_source_t *hyper,const char *order){
    const bool sight_first=std::strcmp(order,"sight-first")==0;
    CHECK(sight_first||std::strcmp(order,"hyper-first")==0);
    auto cfg=obs_data_create();
    obs_data_set_string(cfg,"mode_id","luminance");
    auto *sight=obs_source_create_private("lll.sight.preprocessors_filter","Private chain Sight",cfg);
    obs_data_release(cfg);CHECK(sight);
    FrameCapture f;
    f.set_source_name(obs_source_get_name(source));f.set_capture_size(1280,720);
    std::printf("CHAIN_BEGIN order=%s\n",order);
    auto *first=sight_first?sight:hyper,*second=sight_first?hyper:sight;
    obs_source_filter_add(source,first);
    obs_source_filter_add(source,second);
    CHECK(obs_filter_get_target(first)==source&&obs_filter_get_target(second)==first);
    auto sample=[&](int gray){
        uint32_t w=0,h=0;
        if(!f.get_size(w,h)||w!=1280||h!=720)return false;
        for(int y:{120,360,600})for(int x:{100,320,640,960,1180}){
            uint8_t r=0,g=0,b=0,a=0;
            if(!f.get_pixel(x,y,r,g,b,a)||a<250)return false;
            if(gray>=0){
                if(std::abs(int(r)-gray)>5||r!=g||g!=b)return false;
            }else if(g<150||r>30||b>30)return false;
        }
        return true;
    };
    // OpenCV RGB->gray coefficients: green 150, red 76.
    // The graph rotates RGB: green becomes red; grayscale is unchanged.
    const int expected=sight_first?150:76;
    unsigned matching=0,green=0;
    for(unsigned i=0;i<48;++i){
        hyper_drain_ui();f.tick();matching+=sample(expected);
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    calldata_t args{};CHECK(proc_handler_call(obs_source_get_proc_handler(sight),"sight_preprocessor_stats_v1",&args));
    const auto completed=calldata_int(&args,"completed");calldata_free(&args);
    std::printf("CHAIN_FILTERED completed=%lld expected=%d matching=%u samples=48\n",(long long)completed,expected,matching);
    CHECK(completed>=3&&matching>=4);
    obs_source_filter_remove(source,second);
    obs_source_filter_remove(source,first);
    obs_source_release(sight);
    std::puts("CHAIN_REMOVED");
    for(unsigned i=0;i<12;++i){
        hyper_drain_ui();f.tick();green+=sample(-1);
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    CHECK(green>=3);
    std::printf("CHAIN_RESTORED green=%u samples=12\n",green);
    f.destroy_graphics();std::puts("CHAIN_END");
}
static void check_sight_pair(obs_source_t *source){
    FrameCapture f;
    f.set_source_name(obs_source_get_name(source));f.set_capture_size(1280,720);
    auto cfg=obs_data_create();
    obs_data_set_string(cfg,"mode_id","luminance");
    auto *filter=obs_source_create_private("lll.sight.preprocessors_filter","Private Sight pair",cfg);
    obs_data_release(cfg);CHECK(filter);
    std::puts("SIGHT_PAIR_BEGIN");
    obs_source_filter_add(source,filter);
    unsigned gray=0,visible=0;
    auto sample=[&](bool expect_gray){
        uint32_t w=0,h=0;
        if(!f.get_size(w,h)||w!=1280||h!=720)return false;
        bool lit=false,matched=true;
        for(int y:{120,360,600})for(int x:{100,320,640,960,1180}){
            uint8_t r=0,g=0,b=0,a=0;
            if(!f.get_pixel(x,y,r,g,b,a))return false;
            lit|=r>24||g>24||b>24;
            matched &= expect_gray?(r==g&&g==b):(g>150&&r<30&&b<30);
        }
        if(lit)++visible;
        return lit&&matched;
    };
    auto completed=[&]{
        calldata_t args{};CHECK(proc_handler_call(obs_source_get_proc_handler(filter),"sight_preprocessor_stats_v1",&args));
        const auto n=calldata_int(&args,"completed");calldata_free(&args);return n;
    };
    for(unsigned i=0;i<48;++i){
        f.tick();gray+=sample(true);std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    const auto n=completed();
    CHECK(n>=3 && gray>=4);
    std::printf("SIGHT_PAIR_FILTERED completed=%lld gray=%u visible=%u\n",(long long)n,gray,visible);
    obs_source_filter_remove(source,filter);obs_source_release(filter);
    std::puts("SIGHT_PAIR_REMOVED");
    unsigned color=0;visible=0;
    for(unsigned i=0;i<12;++i){
        f.tick();color+=sample(false);std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    CHECK(color>=3);
    std::printf("SIGHT_PAIR_RESTORED color=%u visible=%u\n",color,visible);
    f.destroy_graphics();std::puts("SIGHT_PAIR_END");
}
#endif
