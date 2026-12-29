#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <limits>

namespace appbridge {
constexpr uint32_t magic=0x31425041; // APB1, little endian
constexpr uint16_t version=1;
constexpr unsigned max_frames=256, channels=2, rate=48000;
struct Packet {
    uint32_t signature;
    uint16_t version, frames;
    uint64_t timestamp_ns;
    float samples[max_frames*channels];
};
constexpr size_t header_size=offsetof(Packet,samples);
static_assert(header_size==16 && sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error PCM protocol v1 requires a little-endian host
#endif
// The fixed-size wire header is unchanged: v1 = 48 kHz; v2 = 44.1 kHz.
inline unsigned sample_rate(const Packet &p) noexcept {
    return p.version==1?48000:p.version==2?44100:0;
}
inline size_t encode_rate(Packet &p,const float *data,unsigned frames,uint64_t ns,unsigned hz) noexcept {
    if(!data || !frames || frames>max_frames || !ns || (hz!=48000 && hz!=44100)) return 0;
    p.signature=magic;p.version=hz==48000?1:2;p.frames=uint16_t(frames);p.timestamp_ns=ns;
    const auto bytes=frames*channels*sizeof(float);
    std::memcpy(p.samples,data,bytes);
    return header_size+bytes;
}
inline size_t encode(Packet &p,const float *data,unsigned frames,uint64_t ns) noexcept {
    return encode_rate(p,data,frames,ns,rate);
}
inline bool validate(const Packet &p,size_t bytes) noexcept {
    return bytes>=header_size && p.signature==magic && sample_rate(p)!=0 &&
        p.frames>0 && p.frames<=max_frames && p.timestamp_ns &&
        bytes==header_size+p.frames*channels*sizeof(float);
}
inline bool valid_bus(std::string_view s) noexcept {
    if(s.empty() || s.size()>32) return false;
    for(char c:s) if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_')) return false;
    return true;
}
inline bool timestamp_ok(uint64_t ts,uint64_t now,uint64_t last) noexcept {
    return ts && ts>last && (ts<=now ? now-ts<=250000000 : ts-now<=100000000);
}
}
