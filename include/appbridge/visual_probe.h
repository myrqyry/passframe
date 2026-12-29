#pragma once
#include <array>
#include <cstdint>
namespace appbridge {
enum Cell : uint8_t { Unknown, Black, White, Magenta, Cyan };
inline std::array<Cell,16> visual_cells(unsigned id){
    std::array<Cell,16> c{};
    c[0]=Magenta;c[15]=Cyan;
    for(unsigned i=0;i<7;++i){
        c[1+i]=(id&(1u<<i))?White:Black;
        c[8+i]=c[1+i]==White?Black:White;
    }
    return c;
}
inline unsigned decode_visual(const std::array<Cell,16> &c){
    if(c[0]!=Magenta||c[15]!=Cyan)return 0;
    unsigned id=0;
    for(unsigned i=0;i<7;++i){
        if(c[1+i]==White && c[8+i]==Black)id|=1u<<i;
        else if(c[1+i]!=Black||c[8+i]!=White)return 0;
    }
    return id<=64?id:0;
}
inline Cell visual_color(unsigned r,unsigned g,unsigned b){
    if(r>200&&g<45&&b>200)return Magenta;
    if(r<45&&g>200&&b>200)return Cyan;
    if(r>200&&g>200&&b>200)return White;
    if(r<45&&g<45&&b<45)return Black;
    return Unknown;
}
}
