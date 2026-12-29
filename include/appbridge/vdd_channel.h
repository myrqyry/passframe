#pragma once
#include <cstdint>
#include <cstddef>
#include <array>

namespace appbridge::vdd {
// Fixed-width wire representation of the Zako sealed channel at revision
// abadb3ae (full revision in docs/zako-vdd.md). Keep Windows
// API handles outside the wire types; these are process-local numbers.
constexpr uint32_t magic=0x5a564446, required_flags=7, max_slots=8;
struct Caps {
    uint32_t size, version, flags, slots, metadata_size, reserved0;
    uint64_t reserved1;
};
struct Request {
    uint32_t size, version, monitor, flags, pid, slots, adapter_low;
    int32_t adapter_high;
    uint64_t reserved;
};
struct SlotHandle {uint64_t texture,reserved;};
struct Response {
    uint32_t size,version,flags,slots,metadata_size,reserved;
    uint64_t metadata,event;
    SlotHandle handles[max_slots];
};
struct Metadata {
    uint32_t magic,version,width,height,format,hdr;
    float max_nits,min_nits,max_fall;
    uint32_t padding;
    uint64_t counter,present_qpc,publish_qpc;
    uint32_t presentation_frame,dirty_rects;
    uint64_t replaced,dropped_held,dropped_acquire;
    uint32_t metadata_size,slots,slot,sequence,adapter_low;
    int32_t adapter_high;
    uint64_t frequency;
};
static_assert(sizeof(Caps)==32 && sizeof(Request)==40 && sizeof(Response)==168);
static_assert(sizeof(Metadata)==128 && offsetof(Metadata,counter)==40 &&
              offsetof(Metadata,metadata_size)==96 && offsetof(Metadata,sequence)==108 &&
              offsetof(Metadata,frequency)==120);
struct Adapter {uint32_t low;int32_t high;};
inline bool valid_caps(const Caps &c,size_t bytes) noexcept {
    return bytes==sizeof(c)&&c.size==sizeof(c)&&c.version==1&&
           c.flags==required_flags&&c.slots>=1&&c.slots<=max_slots&&
           c.metadata_size==sizeof(Metadata)&&!c.reserved0&&!c.reserved1;
}
inline bool valid_handle(uint64_t value) noexcept {
    return value && value!=UINT64_MAX;
}
inline bool valid_response(const Response &r,size_t bytes,const Caps &c) noexcept {
    if(!valid_caps(c,sizeof(c))||bytes!=sizeof(r)||r.size!=sizeof(r)||r.version!=1||
       r.flags!=required_flags||r.slots!=c.slots||r.metadata_size!=c.metadata_size||
       r.reserved||!valid_handle(r.metadata)||!valid_handle(r.event)||r.metadata==r.event) return false;
    for(uint32_t i=0;i<max_slots;++i) {
        const auto &slot=r.handles[i];
        if(slot.reserved)return false;
        if(i>=r.slots){if(slot.texture)return false;continue;}
        if(!valid_handle(slot.texture)||slot.texture==r.metadata||slot.texture==r.event)return false;
        for(uint32_t j=0;j<i;++j)if(slot.texture==r.handles[j].texture)return false;
    }
    return true;
}
inline uint32_t generation(const Metadata &m) noexcept {return m.sequence>>16;}
// Accept only an already coherent snapshot. The Windows mapping reader
// must perform acquire barriers and matching even sequence reads.
inline bool valid_metadata(const Metadata &m,uint32_t slots,Adapter adapter,uint64_t local_frequency,
                           uint64_t now,uint64_t max_age_ticks) noexcept {
    return m.magic==magic&&m.version==1&&m.metadata_size==sizeof(m)&&
           generation(m)&&!(m.sequence&1)&&slots>=1&&slots<=max_slots&&
           m.slots==slots&&m.slot<slots&&m.width&&m.height&&m.width<=16384&&m.height<=16384&&
           uint64_t(m.width)*m.height<=uint64_t(7680)*4320&&
           !m.hdr&&(m.format==28||m.format==87)&& // DXGI RGBA8/BGRA8 UNORM, SDR only
           (adapter.low||adapter.high)&&m.adapter_low==adapter.low&&m.adapter_high==adapter.high&&
           local_frequency&&m.frequency==local_frequency&&m.counter&&m.present_qpc&&
           m.present_qpc<=m.publish_qpc&&m.publish_qpc<=now&&now-m.publish_qpc<=max_age_ticks;
}
// Re-read metadata AFTER acquiring key 1. If a different publication
// won the race, release the lease and retry later instead of attaching
// its timestamp to the wrong texture. The snapshot alone is not a lease.
inline bool same_publication(const Metadata &a,const Metadata &b) noexcept {
    return !(a.sequence&1)&&!(b.sequence&1)&&a.sequence==b.sequence&&
           a.counter==b.counter&&a.slot==b.slot&&a.present_qpc==b.present_qpc&&
           a.publish_qpc==b.publish_qpc&&a.width==b.width&&a.height==b.height&&
           a.format==b.format&&a.hdr==b.hdr&&a.slots==b.slots&&a.frequency==b.frequency&&
           a.adapter_low==b.adapter_low&&a.adapter_high==b.adapter_high;
}
inline bool same_epoch(const Metadata &a,const Metadata &b) noexcept {
    return generation(a)==generation(b)&&a.width==b.width&&a.height==b.height&&
           a.format==b.format&&a.hdr==b.hdr&&a.slots==b.slots&&
           a.adapter_low==b.adapter_low&&a.adapter_high==b.adapter_high&&a.frequency==b.frequency;
}
enum class Admission {fresh,duplicate,reopen};
class Cursor {
    Metadata last_{};
    bool ready_=false;
public:
    // Only call with validated snapshots. Generation/mode changes require
    // reopening the actual handles, not just resetting a frame counter.
    Admission inspect(const Metadata &m) const noexcept {
        if(!ready_)return Admission::fresh;
        if(!same_epoch(m,last_)||m.counter<last_.counter||m.publish_qpc<last_.publish_qpc)
            return Admission::reopen;
        if(m.counter==last_.counter)return Admission::duplicate;
        return Admission::fresh;
    }
    // Commit only after GPU copy completion and release to the producer.
    bool commit(const Metadata &m) noexcept {
        if(inspect(m)!=Admission::fresh)return false;
        last_=m;ready_=true;return true;
    }
    void reset() noexcept {ready_=false;last_={};}
};
enum class Acquire {held,busy,broken};
inline Acquire acquire_result(int32_t result) noexcept {
    // HRESULT WAIT_TIMEOUT and WAIT_ABANDONED are nonnegative!
    // SUCCEEDED(hr) does not prove ownership of the keyed mutex.
    return result==0?Acquire::held:result==258?Acquire::busy:Acquire::broken;
}
}
