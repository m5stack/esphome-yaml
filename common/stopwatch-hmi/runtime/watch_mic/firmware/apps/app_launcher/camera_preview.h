// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace watchha::preview {
constexpr int side=466;
// Cap request rate, not the time spent idle AFTER a complete frame.
inline uint32_t waitMs(uint32_t elapsed,unsigned failures){
    if(failures)return 250u << std::min(failures-1,3u);
    return elapsed<125 ? 125-elapsed : 1;
}
// M5GFX decodes at native JPEG scale into the top left of a 466-stride sprite.
// Expand in reverse order, so no unread pixel is overwritten. All RGB565 values
// stay in display byte order. Duplicate rows use a bulk copy rather than mapping.
inline void expand(uint16_t* pixels,int src){
    if(src<=0 || src>=side)return;
    uint16_t map[side];
    for(int i=0;i<side;++i)map[i]=((2*i+1)*src)/(2*side);
    for(int y=side-1;y>=0;--y){
        auto* row=pixels+y*side;
        if(y+1<side && map[y]==map[y+1]){
            std::memcpy(row,row+side,side*sizeof(uint16_t));
        }else{
            const auto* input=pixels+map[y]*side;
            for(int x=side-1;x>=0;--x)row[x]=input[map[x]];
        }
    }
}
}
