// Shared native-pixel art. No bitmap cache, allocations, board or time dependencies.
// G is Arduino_GFX on devices and a raster target in the host preview tool.
#pragma once
#include <stdint.h>
namespace ui { namespace relayart {
constexpr uint16_t sky=0x0844, far=0x10A7, edge=0x6375, steel=0x31AE,
    cyan=0x4E7F, amber=0xFEA9, mint=0x7FB7, white=0xFFDC, dark=0x18E9;
template<class G> void stars(G *g) {
    g->fillScreen(sky);
    for (int i=0;i<12;++i) {
        int x=6+(i*37)%116, y=26+(i*19)%65;
        g->drawPixel(x,y,(i%3)?steel:edge);
        if(i%4==0) g->drawFastHLine(x-1,y,3,steel);
    }
    g->fillCircle(110,39,14,far);
    g->drawLine(98,43,120,31,steel);
    g->drawLine(99,47,123,34,far);
    // Distant relay mast, deliberately below foreground contrast.
    g->fillRect(59,50,3,21,far);
    g->fillRect(49,55,22,3,far);
    g->fillRect(54,59,12,4,far);
}
// Identity is independent of viewer, role, chapter and animation pose.
enum class Hero : uint8_t { Nova=0, Echo=1 };
constexpr Hero heroForSlot(uint8_t slot) { return (slot&1)?Hero::Echo:Hero::Nova; }
constexpr uint16_t heroColor(Hero hero) { return hero==Hero::Nova?cyan:amber; }
constexpr const char *heroName(Hero hero) { return hero==Hero::Nova?"NOVA":"ECHO"; }
template<class G> void astronaut(G *g,int x,int foot,Hero hero,int frame=0,bool jump=false) {
    uint16_t c=heroColor(hero);
    g->fillRect(x-4,foot-16,8,7,c);
    g->fillRect(x-5,foot-14,10,4,c);
    g->fillRect(x-3,foot-15,7,4,dark);
    g->drawFastHLine(x-2,foot-15,4,white);
    g->fillRect(x-3,foot-8,6,5,c);
    if(hero==Hero::Nova) { g->drawFastVLine(x-2,foot-19,3,c); g->drawPixel(x-2,foot-19,white); }
    else g->fillRect(x-6,foot-9,3,5,steel); // backpack silhouette
    int stride=jump?2:(frame%4==1?2:frame%4==3?-2:0);
    g->fillRect(x-4-stride,foot-3,3,3,c);
    g->fillRect(x+1+stride,foot-3,3,3,c);
    g->drawLine(x-3,foot-7,x-6,foot-4-(jump?3:0),c);
    g->drawLine(x+3,foot-7,x+6,foot-6-(jump?2:0),c);
}
template<class G> void platform(G *g,int x,int y,int w) {
    g->fillRect(x,y,w,10,steel);
    g->drawFastHLine(x,y,w,edge);
    g->drawFastHLine(x,y+1,w,white);
    for(int k=4;k<w-2;k+=8) g->fillRect(x+k,y+5,3,2,amber);
    g->fillRect(x+4,y+10,w>12?w-8:1,5,dark);
}
// The same airlock anchors both chapters; it is visual, not a new collider.
template<class G> void airlock(G *g,int x,int base,bool powered,int opening=0) {
    g->fillRect(x-7,base-33,15,33,steel);
    g->drawRect(x-7,base-33,15,33,edge);
    g->fillRect(x-5,base-30,11,29,dark);
    const int slit=powered?(opening<0?0:opening>9?9:opening):0;
    g->fillRect(x-slit/2,base-29,slit,28,sky);
    g->drawFastHLine(x-5,base-31,11,powered?mint:edge);
    g->drawFastVLine(x+5,base-27,4,powered?mint:amber);
}
template<class G> void builderPortrait(G *g,Hero hero) {
    g->fillRect(96,20,28,39,sky);
    g->drawRect(96,20,28,39,steel);
    astronaut(g,110,56,hero);
}
// Visual time never advances Session. The host's ready/commit gates remain intact.
template<class G> void chapterScene(G *g,uint32_t elapsed,bool complete) {
    stars(g);
    platform(g,4,94,120);
    airlock(g,110,94,true,elapsed/100);
    g->drawFastHLine(8,107,92,mint);
    for(int i=0;i<8;++i) g->fillRect(7+i*11,109,7,3,amber);
    if(complete) {
        astronaut(g,49,94,Hero::Nova);
        astronaut(g,76,94,Hero::Echo);
        g->drawLine(55,88,70,88,mint);
    } else {
        int move=elapsed<300?0:(elapsed-300)/15;
        if(move>46)move=46;
        const int frame=move>0&&move<46?(elapsed/110)%4:0;
        astronaut(g,20+move,94,Hero::Nova,frame);
        astronaut(g,42+move,94,Hero::Echo,frame);
    }
}
template<class G> void brackets(G *g,int x,int y,bool active) {
    uint16_t c=active?mint:edge;
    for(int dx=-1;dx<=1;dx+=2) for(int dy=-1;dy<=1;dy+=2) {
        int a=x+dx*11,b=y+dy*11;
        g->drawFastHLine(dx<0?a:a-3,b,4,c);
        g->drawFastVLine(a,dy<0?b:b-3,4,c);
    }
}
template<class G> void burst(G *g,int x,int y,uint16_t color,int step) {
    for(int i=0;i<6;++i) {
        const int8_t dx[6]={-1,0,1,1,0,-1},dy[6]={-1,-1,-1,1,1,1};
        g->fillRect(x+dx[i]*(5+step),y+dy[i]*(4+step),2,2,color);
    }
}
}} // namespace ui::relayart
