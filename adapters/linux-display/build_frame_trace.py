"""Snapshot the current experimental source; instrument only the private copy."""
import argparse,hashlib,json,shutil,subprocess,tempfile
from pathlib import Path

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native-faults",action="store_true",help="Instrument private snapshot only with native wakeup fault injection")
    parser.add_argument("--native-drain",action="store_true",help="Hold one real pending output until source retirement in private snapshot")
    parser.add_argument("--native-resize",action="store_true",help="Hold pending output before each real geometry transition in private snapshot")
    parser.add_argument("--vulkan-drain",action="store_true",help="Hold a real pending Vulkan input lease until private source retirement")
    parser.add_argument("--vulkan-hint-fault",action="store_true",help="Fail one native Vulkan notification registration in private snapshot")
    parser.add_argument("--producer-resize",action="store_true",help="Hold an unread producer buffer across private resize and retirement")
    parser.add_argument("--vulkan-resize",action="store_true",help="Hold a submitted Vulkan buffer across private resize and retirement")
    parser.add_argument("--producer-faults",action="store_true",help="Withhold or reject producer readiness in private snapshot")
    parser.add_argument("--gpu-exchange-test",action="store_true",help="Trace accepted scoped GPU visits in private snapshot")
    parser.add_argument("--gpu-fanout",action="store_true",help="Count actual visits and allow private matched fallback control")
    args=parser.parse_args()
    if sum((args.native_faults,args.native_drain,args.native_resize,args.vulkan_drain,args.vulkan_hint_fault,args.producer_resize,args.vulkan_resize,args.producer_faults,args.gpu_exchange_test,args.gpu_fanout))>1:parser.error("Select only one private fixture")
    root=Path(__file__).resolve().parents[2]
    src=root/"adapters/linux-display"
    dest=Path(tempfile.mkdtemp(prefix="display-frame-trace.",dir=root/"build"))
    snapshot=dest/"source";snapshot.mkdir()
    names=("CMakeLists.txt","source.cpp","obs_test.cpp","presentation.hpp","vulkan_layout.hpp","vulkan_probe.cpp","vulkan_async_probe.cpp","frame_trace.hpp","gpu_frame_v1.h")
    for n in names:shutil.copy2(src/n,snapshot/n)
    manifest={n:hashlib.sha256((snapshot/n).read_bytes()).hexdigest() for n in names}
    (dest/"snapshot.json").write_text(json.dumps(manifest,indent=2)+"\n")
    p=snapshot/"source.cpp";s=p.read_text()
    def replace(a,b):
        nonlocal s
        if s.count(a)!=1:raise ValueError("Snapshot hook changed: "+a)
        s=s.replace(a,b)
    replace('#include "presentation.hpp"','#include "presentation.hpp"\n#include "frame_trace.hpp"')
    replace('    std::string serial;','    FrameTrace trace;\n    uint64_t trace_start=0,trace_id=0;\n    std::string serial;')
    replace('        if(worker.joinable())worker.join();','        if(worker.joinable())worker.join();\n        trace.dump();')
    replace('width.store(front_w);height.store(front_h);++published;','width.store(front_w);height.store(front_h);++published;trace.published();')
    replace('    void submit(pw_buffer *b){','    void submit(pw_buffer *b){\n        trace_start=FrameTrace::now();trace_id=trace.latest;')
    replace('        bool ok=false;\n        {\n            Graphics g;','        const auto trace_converted=FrameTrace::now();\n        bool ok=false;\n        {\n            Graphics g;\n            const auto trace_locked=FrameTrace::now();')
    replace('if(fence){ok=true;++submitted;pending=true;lease=returned?nullptr:b;}','if(fence){ok=true;++submitted;pending=true;lease=returned?nullptr:b;trace.submitted(trace_id,trace_start,trace_converted,trace_locked);}')
    replace('            ++s.received;','''            ++s.received;
            const auto *h=b->buffer?static_cast<const spa_meta_header *>(spa_buffer_find_meta_data(b->buffer,SPA_META_Header,sizeof(spa_meta_header))):nullptr;
            s.trace.arrival(h?int64_t(h->seq):-1,h?h->pts:-1);''')
    replace('            gs_draw_sprite(texture,0,s.front_w,s.front_h);','            gs_draw_sprite(texture,0,s.front_w,s.front_h);\n            s.trace.drawn();')
    if args.gpu_fanout:
        replace('    uint64_t publication_sequence=0,publication_ns=0;', '    uint64_t publication_sequence=0,publication_ns=0;\n    unsigned fanout_visits=0;')
        replace('        return visitor(ctx,&frame)==1?1:0;', """        const int accepted=visitor(ctx,&frame)==1?1:0;
        if(accepted)++s.fanout_visits;
        return accepted;""")
        replace('        p->context=opaque;p->visit=visit_frame;', """        const char *mode=std::getenv("APPBRIDGE_TEST_GPU_FANOUT");
        if(mode && std::strcmp(mode,"fallback")==0)return;
        p->context=opaque;p->visit=visit_frame;""")
        replace('        trace.dump();','        trace.dump();\n        std::printf("GPU_FANOUT_PROVIDER visits=%u\\n",fanout_visits);')
        (dest/"gpu-fanout-fixture.txt").write_text("Private matched fanout benchmark; never install.\n")
    if args.gpu_exchange_test:
        replace('        return visitor(ctx,&frame)==1?1:0;', """        const int accepted=visitor(ctx,&frame)==1?1:0;
        if(accepted)std::printf("GPU_EXCHANGE_VISIT %llu\\n",(unsigned long long)frame.sequence);
        return accepted;""")
        (dest/"gpu-exchange-fixture.txt").write_text("Private scoped GPU visit trace; never install.\n")
    if args.native_faults:
        # Never change production source or the actual GL completion authority.
        # One fault, before any successful native frame; all subsequent frames
        # must use the real polling fallback.
        replace('#include "frame_trace.hpp"','#include "frame_trace.hpp"\n#include <sys/eventfd.h>')
        replace('    uint32_t native_mask=0;','''    uint32_t native_mask=0;
    bool fault_fired=false;
    bool inject(const char *mode){
        const char *requested=std::getenv("APPBRIDGE_TEST_NATIVE_FAULT");
        if(fault_fired||!requested||std::strcmp(requested,mode))return false;
        fault_fired=true;std::printf("NATIVE_FAULT %s\\n",mode);return true;
    }''')
        replace('        static_cast<Source *>(data)->native_mask|=mask;', '''        auto *s=static_cast<Source *>(data);
        s->native_mask|=s->inject("error")?SPA_IO_ERR:mask;''')
        replace('            if(native_fd.value<0){native_supported=false;++native_fallbacks;}','''            if(native_fd.value>=0 && inject("export")){close(native_fd.value);native_fd.value=-1;}
            if(native_fd.value<0){native_supported=false;++native_fallbacks;}''')
        replace('            ++native_armed;','''            ++native_armed;
            if(inject("late"))pw_loop_update_io(pw_main_loop_get_loop(mainloop),native_watch,0);
''')
        replace('        native_watch=pw_loop_add_io(','''        if(inject("missing")){
            close(native_fd.value);
            native_fd.value=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
            if(native_fd.value<0)throw std::runtime_error("Fixture eventfd creation failed");
        }
        native_watch=inject("register")?nullptr:pw_loop_add_io(''')
        replace('                auto status=glClientWaitSync(fence,0,0);','''                auto status=glClientWaitSync(fence,0,0);
#ifdef APPBRIDGE_VULKAN_PROBE
                // Only withhold completion; never manufacture success.
                if(native_watch && !drain && native_mask && inject("early"))
                    if(status==GL_ALREADY_SIGNALED||status==GL_CONDITION_SATISFIED)status=GL_TIMEOUT_EXPIRED;
#endif''')
        (dest/"native-fault-fixture.txt").write_text("Private fault-injection snapshot; never install.\n")
    if args.vulkan_hint_fault:
        replace('#include "frame_trace.hpp"','#include "frame_trace.hpp"\n#include <sys/eventfd.h>')
        replace('    uint32_t vk_hint_mask=0;', """    uint32_t vk_hint_mask=0;
    bool hint_fault_fired=false;
    bool inject_hint(const char *mode){
        const char *requested=std::getenv("APPBRIDGE_TEST_VULKAN_HINT_FAULT");
        if(!requested)requested="registration";
        if(hint_fault_fired || std::strcmp(mode,requested))return false;
        hint_fault_fired=true;
        std::printf("VULKAN_HINT_FAULT %s\\n",mode);return true;
    }""")
        replace('        const int fd=converter->take_completion_hint();', """        int fd=converter->take_completion_hint();
        if(fd>=0 && inject_hint("immediate")){close(fd);fd=-1;}
        if(fd>=0 && inject_hint("missing")){
            close(fd);fd=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
            if(fd<0)throw std::runtime_error("Fixture eventfd creation failed");
        }""")
        replace('        vk_hint_watch=pw_loop_add_io(', """        if(inject_hint("registration")){fallback_vk_hint();return;}
        vk_hint_watch=pw_loop_add_io(""")
        replace('        static_cast<Source *>(data)->vk_hint_mask|=mask;', """        auto *s=static_cast<Source *>(data);
        s->vk_hint_mask|=s->inject_hint("error")?SPA_IO_ERR:mask;""")
        (dest/"vulkan-hint-fault-fixture.txt").write_text("Private notification fault; never install.\n")
    if args.producer_faults:
        replace('    bool producer_waited=false;', """    bool producer_waited=false,producer_fault_fired=false;
    const char *producer_fault=nullptr;""")
        replace('            if(!producer_fence->ready(producer_plane)){', """            if(!producer_fault_fired && published==30){
                producer_fault_fired=true;
                producer_fault=std::getenv("APPBRIDGE_TEST_PRODUCER_FAULT");
                if(producer_fault)std::printf("PRODUCER_FAULT %s\\n",producer_fault);
            }
            if(producer_fault && !std::strcmp(producer_fault,"error"))
                throw std::runtime_error("DMA-BUF producer fence failed");
            // Never manufacture positive readiness. A timeout withholds it.
            if((producer_fault && !std::strcmp(producer_fault,"timeout")) || !producer_fence->ready(producer_plane)){""")
        (dest/"producer-fault-fixture.txt").write_text("Private negative producer-readiness fixture; never install.\n")
    if args.vulkan_drain:
        replace('    pw_buffer *vk_lease=nullptr;', '    pw_buffer *vk_lease=nullptr;\n    bool vk_drain_held=false;')
        replace('        if(!vk_lease)return;', """        if(!vk_lease)return;
        // Withhold collection only; real submission and fence remain intact.
        if(!drain && published==30){
            if(!vk_drain_held){
                vk_drain_held=true;
                if(vk_hint_watch)pw_loop_update_io(pw_main_loop_get_loop(mainloop),vk_hint_watch,0);
                std::puts("VULKAN_DRAIN_HELD");
            }
            return;
        }""")
        replace('            ++vk_drained;converted.reset();return;', """            ++vk_drained;converted.reset();
            if(vk_drain_held && !vk_lease && !converter->in_flight() && !converted)
                std::puts("VULKAN_DRAIN_CLEAN");
            return;""")
        (dest/"vulkan-drain-fixture.txt").write_text("Private Vulkan input retirement snapshot; never install.\n")
    if args.native_drain:
        replace('    uint32_t native_mask=0;','    uint32_t native_mask=0;\n    bool drain_held=false;\n    unsigned drain_closes=0,drain_close_errors=0;')
        replace('if(native_fd.value>=0){close(native_fd.value);native_fd.value=-1;}',
                'if(native_fd.value>=0){if(close(native_fd.value)==0)++drain_closes;else ++drain_close_errors;native_fd.value=-1;}')
        replace('        if(!pending)return;','''        if(!pending)return;
#ifdef APPBRIDGE_VULKAN_PROBE
        if(native_watch && published==30 && !drain){
            if(!drain_held){
                drain_held=true;
                // Keep the registered watch and fd owned until retirement,
                // but disable readiness dispatch to avoid a busy loop.
                pw_loop_update_io(pw_main_loop_get_loop(mainloop),native_watch,0);
                std::puts("NATIVE_DRAIN_HELD");
            }
            return;
        }
#endif''')
        replace('        converted.reset();\n#endif\n        auto *b=lease;', '''        converted.reset();
        if(drain_held && drain && !native_watch && native_fd.value<0 && !converted && !fence)
            std::printf("NATIVE_DRAIN_CLEAN closes=%u errors=%u\\n",drain_closes,drain_close_errors);
#endif
        auto *b=lease;''')
        (dest/"native-drain-fixture.txt").write_text("Private pending-drain snapshot; never install.\n")
    if args.producer_resize or args.vulkan_resize:
        replace('    pw_buffer *producer_lease=nullptr;', '    pw_buffer *producer_lease=nullptr;\n    unsigned stage_held=0,stage_drained=0;')
        if args.producer_resize:
            replace('        if(drain || !publish || failed || stop.load()){cancel_producer(requeue);return;}', """        if(!drain && !failed && !stop.load() && stage_drained<3 && published==30*(stage_drained+1)){
            if(stage_held==stage_drained){
                ++stage_held;defer_producer();
                if(producer_watch)pw_loop_update_io(pw_main_loop_get_loop(mainloop),producer_watch,0);
                std::printf("RESIZE_HELD %u %u %u\\n",stage_held,producer_w,producer_h);
                std::fflush(stdout);
            }
            return;
        }
        if(drain || !publish || failed || stop.load()){cancel_producer(requeue);return;}""")
            replace('        ++producer_cancelled;++dropped;', """        ++producer_cancelled;++dropped;
        if(stage_held==stage_drained+1 && !producer_watch && !producer_fence && !producer_lease){
            ++stage_drained;
            std::printf("STAGE_DRAIN %u requeue=%d\\n",stage_drained,int(requeue));
            std::fflush(stdout);
        }""")
        else:
            replace('        if(!vk_lease)return;', """        if(!vk_lease)return;
        if(!drain && stage_drained<3 && published==30*(stage_drained+1)){
            if(stage_held==stage_drained){
                ++stage_held;
                if(vk_hint_watch)pw_loop_update_io(pw_main_loop_get_loop(mainloop),vk_hint_watch,0);
                std::printf("RESIZE_HELD %u %u %u\\n",stage_held,vk_w,vk_h);
                std::fflush(stdout);
            }
            return;
        }""")
            replace('            ++vk_drained;converted.reset();return;', """            ++vk_drained;converted.reset();
            if(stage_held==stage_drained+1 && !vk_lease && !vk_hint_watch && !converter->in_flight() && !converted){
                ++stage_drained;
                std::printf("STAGE_DRAIN %u requeue=%d\\n",stage_drained,int(requeue));
                std::fflush(stdout);
            }
            return;""")
        (dest/("producer-resize-fixture.txt" if args.producer_resize else "vulkan-resize-fixture.txt")).write_text("Private stage resize fixture; never install.\n")
    if args.native_resize:
        replace('    uint32_t native_mask=0;','    uint32_t native_mask=0;\n    unsigned resize_held=0,resize_drained=0,resize_closes=0,resize_errors=0;')
        replace('if(native_fd.value>=0){close(native_fd.value);native_fd.value=-1;}',
                'if(native_fd.value>=0){if(close(native_fd.value)==0)++resize_closes;else ++resize_errors;native_fd.value=-1;}')
        replace('        if(!pending)return;','''        if(!pending)return;
#ifdef APPBRIDGE_VULKAN_PROBE
        if(native_watch && !drain && resize_drained<3 && published==30*(resize_drained+1)){
            if(resize_held==resize_drained){
                ++resize_held;
                pw_loop_update_io(pw_main_loop_get_loop(mainloop),native_watch,0);
                std::printf("RESIZE_HELD %u %u %u\\n",resize_held,format.size.width,format.size.height);
                std::fflush(stdout);
            }
            return;
        }
#endif''')
        replace('        converted.reset();\n#endif\n        auto *b=lease;', '''        converted.reset();
        if(drain && resize_held==resize_drained+1 && !native_watch && native_fd.value<0 && !converted && !fence){
            ++resize_drained;
            std::printf("RESIZE_DRAIN %u closes=%u errors=%u\\n",resize_drained,resize_closes,resize_errors);
            std::fflush(stdout);
        }
#endif
        auto *b=lease;''')
        (dest/"native-resize-fixture.txt").write_text("Private live mode transition snapshot; never install.\n")
    p.write_text(s)
    (dest/"instrumented-sha256.txt").write_text(hashlib.sha256(p.read_bytes()).hexdigest()+"\n")
    subprocess.run(["cmake","-S",str(snapshot),"-B",str(dest/"build"),"-DAPPBRIDGE_VULKAN_PROBE=ON","-DCMAKE_BUILD_TYPE=Release"],check=True)
    subprocess.run(["cmake","--build",str(dest/"build"),"--target","appbridge-virtual-display","-j2"],check=True)
    print("TRACE_MODULE="+str(dest/"build/appbridge-virtual-display.so"),flush=True)
if __name__=="__main__":main()
