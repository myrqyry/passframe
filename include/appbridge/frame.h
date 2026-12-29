#pragma once
#include <cstdint>
#include <cstddef>
namespace appbridge {
// AFT1: draw start, swap entry, and swap return on CLOCK_MONOTONIC.
// These are CPU-side boundaries, never scanout or GPU completion timestamps.
struct FramePacket {
    uint32_t magic, version;
    uint64_t sequence, draw_ns, swap_ns, done_ns;
};
constexpr uint32_t frame_magic=0x31544641;
static_assert(sizeof(FramePacket)==40 && offsetof(FramePacket,sequence)==8);
inline bool valid_frame(const FramePacket &p,size_t bytes) noexcept {
    return bytes==sizeof(p) && p.magic==frame_magic && p.version==1 && p.sequence
        && p.draw_ns && p.draw_ns<=p.swap_ns && p.swap_ns<=p.done_ns;
}
}
