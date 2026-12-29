"""Generate a private timing snapshot of production FrameCapture; no installed code edits."""
import argparse
from pathlib import Path

def snapshot(source):
    def replace(old,new):
        nonlocal source
        if source.count(old)!=1:raise ValueError("FrameBridge snapshot anchor changed: "+old)
        source=source.replace(old,new)
    replace('#include "frame-capture.hpp"','''#include "frame-capture.hpp"
#include <util/platform.h>
#include <cstdio>
namespace {
struct Profile {
    uint64_t start=os_gettime_ns(),wait=0,alloc=0,map=0,copy=0,unmap=0,draw=0,stage=0;
    ~Profile(){
        const auto total=os_gettime_ns()-start;
        std::printf("FB_PROFILE %llu %llu %llu %llu %llu %llu %llu %llu\\n",
          (unsigned long long)total,(unsigned long long)wait,(unsigned long long)alloc,
          (unsigned long long)map,(unsigned long long)copy,(unsigned long long)unmap,
          (unsigned long long)draw,(unsigned long long)stage);
    }
};
thread_local Profile *profile=nullptr;
struct Span {
    uint64_t &out,start=os_gettime_ns();
    ~Span(){out+=os_gettime_ns()-start;}
};
}''')
    replace('void FrameCapture::tick()\n{','''void FrameCapture::tick()
{
    Profile measurement;profile=&measurement;''')
    replace('    obs_enter_graphics();\n    ensure_resources(cap_w, cap_h);','''    {Span span{profile->wait};obs_enter_graphics();}
    {Span span{profile->alloc};ensure_resources(cap_w,cap_h);}''')
    replace('    if (!gs_stagesurface_map(stagesurface_, &gpu_data, &linesize))\n        return false;','''    bool mapped=false;
    {Span span{profile->map};mapped=gs_stagesurface_map(stagesurface_,&gpu_data,&linesize);}
    if(!mapped)return false;''')
    if "snapshots_.acquire(w,h)" in source:
        replace('    auto frame=snapshots_.acquire(w,h);',"""    PixelSnapshots::Writable frame;
    {Span span{profile->alloc};frame=snapshots_.acquire(w,h);}""")
        replace('    if(valid)\n        for(uint32_t row=0;row<h;++row)','    if(valid){\n        Span span{profile->copy};\n        for(uint32_t row=0;row<h;++row)')
        replace('                   gpu_data+size_t(row)*linesize,size_t(w)*4);\n    gs_stagesurface_unmap(stagesurface_);',
                '                   gpu_data+size_t(row)*linesize,size_t(w)*4);\n    }\n    {Span span{profile->unmap};gs_stagesurface_unmap(stagesurface_);}')
    else:
        replace('    bool published = false;\n\n    {','    bool published = false;\n\n    {\n        Span span{profile->copy};')
        replace('    gs_stagesurface_unmap(stagesurface_);\n    return published;','    {Span span{profile->unmap};gs_stagesurface_unmap(stagesurface_);}\n    return published;')
    replace('                gs_stage_texture(s.surface,frame->texture);s.staged=true;return 1;',
            '                {Span span{profile->stage};gs_stage_texture(s.surface,frame->texture);}s.staged=true;return 1;')
    replace('    gs_texrender_reset(texrender_);\n    bool rendered = false;',
            '    const auto draw_start=os_gettime_ns();\n    gs_texrender_reset(texrender_);\n    bool rendered = false;')
    replace('    // Stage the rendered texture so it can be mapped to CPU on the next tick',
            '    profile->draw+=os_gettime_ns()-draw_start;\n    // Stage the rendered texture so it can be mapped to CPU on the next tick')
    replace('            gs_stage_texture(stagesurface_, texture);','            {Span span{profile->stage};gs_stage_texture(stagesurface_,texture);}')
    return source

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("source",type=Path);p.add_argument("output",type=Path);a=p.parse_args()
    a.output.write_text(snapshot(a.source.read_text()))
