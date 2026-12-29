#pragma once
#include <array>
#include <cstdint>
namespace appbridge::display_delay {
constexpr std::array<unsigned,8> schedule{0,80,80,0,80,0,0,80};
constexpr uint64_t offset(unsigned event,uint64_t constant,bool interleaved){
    return interleaved?uint64_t(schedule[event])*1000000ull:constant;
}
}
