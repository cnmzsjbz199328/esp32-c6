// Shared native-pixel art. No bitmap cache, allocations, board or time dependencies.
// G is Arduino_GFX on devices and a raster target in the host preview tool.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include "../core/coop/coop_game.h"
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

// ---------------------------------------------------------------- chapter 1 "THE SPLIT"
// Each board draws its own side only. ECHO draws through Flip, so both runners walk towards
// the seam between the boards (NOVA's board on the left). Text is drawn by the screen.
template<class G> struct Flip {
    G *g; bool on;
    int fx(int x,int w=1) const { return on?128-x-w:x; }
    void drawPixel(int x,int y,uint16_t c){g->drawPixel(on?127-x:x,y,c);}
    void fillRect(int x,int y,int w,int h,uint16_t c){if(w>0&&h>0)g->fillRect(fx(x,w),y,w,h,c);}
    void drawFastHLine(int x,int y,int w,uint16_t c){if(w>0)g->drawFastHLine(fx(x,w),y,w,c);}
    void drawFastVLine(int x,int y,int h,uint16_t c){g->drawFastVLine(fx(x),y,h,c);}
    void drawLine(int x0,int y0,int x1,int y1,uint16_t c){g->drawLine(fx(x0),y0,fx(x1),y1,c);}
    void fillCircle(int x,int y,int r,uint16_t c){g->fillCircle(fx(x),y,r,c);}
    void drawRect(int x,int y,int w,int h,uint16_t c){if(w>0&&h>0)g->drawRect(fx(x,w),y,w,h,c);}
    void fillScreen(uint16_t c){g->fillScreen(c);}
};
constexpr int kSplitGround=92, kSplitRunnerX=34, kSplitCorridorX=20;
constexpr uint16_t red=0xFB4B;
template<class G> void splitFloor(G *g,int x,int w) {
    g->fillRect(x,kSplitGround,w,10,steel);
    g->drawFastHLine(x,kSplitGround,w,edge);
    g->drawFastHLine(x,kSplitGround+1,w,white);
    g->fillRect(x,kSplitGround+10,w,4,dark);
}
template<class G> void face(G *g,int x,int y,Hero hero) {  // 7x6 helmet
    const uint16_t c=heroColor(hero);
    g->fillRect(x,y,7,6,c); g->fillRect(x+1,y+1,5,3,dark); g->drawFastHLine(x+2,y+1,3,white);
    if(hero==Hero::Nova) g->drawFastVLine(x+2,y-2,2,c);
}
// One side's world with the camera on its runner. The panels are the partner's colour.
template<class G> void splitWorld(G *g,const coop::SplitSec &S,const coop::SplitCfg &c,const coop::SplitState &st,int side,uint32_t now) {
    using namespace coop;
    const SplitRunner &q=st.r[side&1], &o2=st.r[(side&1)^1];
    const int px=q.x/100, cam=px-kSplitRunnerX, G0=kSplitGround;
    const uint16_t light=heroColor(heroForSlot((side&1)^1));
    const SplitSide &d=S.side[side&1];
    splitFloor(g,0,128);
    const int ex=S.length-cam;  // the way on: an open door at the section end
    if(ex>-20&&ex<140) airlock(g,ex+8,G0,true,9);
    for(int i=0;i<d.n&&i<kMaxThings;++i) if(d.t[i].kind==SK_GAP) {
        const int x=d.t[i].x-cam, w=d.t[i].w;
        g->fillRect(x,G0,w,14,sky);
        g->drawFastVLine(x-1,G0,12,white);
        g->drawFastVLine(x+w,G0,12,white);
    }
    for(int i=0;i<d.n&&i<kMaxThings;++i) {
        const SplitThing &o=d.t[i];
        const int x=o.x-cam;
        if(x<-40||x>168) continue;
        switch(o.kind) {
            case SK_GAP:
                if(q.lit) { g->fillRect(x,G0,o.w,4,light); g->drawFastHLine(x,G0+1,o.w,white); }
                else if(splitBridge(q)) { if((now/90)%2) for(int k=0;k<o.w;k+=6) g->fillRect(x+k,G0,3,3,light); }
                else for(int k=1;k<o.w;k+=4) g->drawPixel(x+k,G0+1,light);
                break;
            case SK_WALL:
                if(q.lit) { g->fillRect(x,G0-34,4,34,light); g->drawFastVLine(x+1,G0-34,34,white); }
                else for(int k=2;k<34;k+=4) g->drawPixel(x+1,G0-k,light);
                g->fillRect(x-1,G0-38,6,3,edge);
                break;
            case SK_FLAG:
                g->drawFastVLine(x,G0-12,12,edge);
                g->fillRect(x+1,G0-12,5,4,q.flag>=o.x?heroColor(heroForSlot(side&1)):steel);
                break;
            case SK_SYNC: {
                const bool there=o2.x+(int32_t)c.body_px*100+c.speed_cpx>=(int32_t)o.x*100;
                airlock(g,x+7,G0,true,there?9:0);
                if(there) face(g,x+4,G0-44,heroForSlot((side&1)^1));  // the partner is at the door too
                break;
            }
            default: break;
        }
    }
    if(q.stop==SS_FALLEN) {
        const int foot=G0+10+(c.respawn_ticks-q.t)/4;
        if(foot<150) astronaut(g,px-cam,foot,heroForSlot(side&1),0,true);
    } else {
        astronaut(g,px-cam,G0,heroForSlot(side&1),q.stop==SS_WALK?px/4:0);
    }
}
// The prologue: one corridor across both boards, a fixed camera. My lamp is lit by the partner.
template<class G> void splitCorridor(G *g,const coop::SplitState &st,int side,int shake) {
    const coop::SplitRunner &q=st.r[side&1];
    const uint16_t c=heroColor(heroForSlot((side&1)^1));
    splitFloor(g,0,128);
    g->fillRect(0,22,128,6,steel); g->drawFastHLine(0,28,128,edge);
    const bool lit=q.lit||q.lamp;
    for(int i=0;i<4;++i) {
        const int x=14+i*33+shake;
        g->drawFastVLine(x-12,28,64,far);
        g->fillRect(x,29,8,3,i==2&&lit?c:edge);
        if(i==2&&lit) for(int j=0;j<22;++j) if(j%2) g->drawFastHLine(x-j/3,33+j*2,8+2*(j/3),dark);
    }
    const int px=q.x/100;
    astronaut(g,px+kSplitCorridorX+shake,kSplitGround,heroForSlot(side&1),q.stop==coop::SS_WALK?px/4:0);
}
// After the prologue the corridor tears at the seam and throws each runner back.
template<class G> void splitTear(G *g,int side,uint32_t ms) {
    const int shake=ms<600?(int)((ms/40)%3)-1:0;
    splitFloor(g,0,128);
    g->fillRect(0,22,128,6,steel); g->drawFastHLine(0,28,128,edge);
    for(int i=0;i<4;++i) { const int x=14+i*33+shake; g->drawFastVLine(x-12,28,64,far); g->fillRect(x,29,8,3,edge); }
    const int end_x=88+kSplitCorridorX;  // where the prologue left the runner (its section length)
    if(ms<600) { astronaut(g,end_x+shake,kSplitGround,heroForSlot(side&1)); return; }
    const int tear=ms>900?78:128-(int)(ms-600)*50/300;
    for(int x=tear;x<128;++x) { const int j=(x*7)%5; g->fillRect(x,20+j,1,108,sky); }
    for(int i=0;i<9;++i) g->fillRect(tear+2+(i*11)%44,34+(i*23+(int)ms/20)%70,3+i%3,3,i%2?steel:edge);
    g->drawLine(tear,92,tear+10,110,red); g->drawLine(tear,24,tear+8,40,red);
    const int back=ms>=1200?kSplitRunnerX:end_x-(int)(ms-600)*(end_x-kSplitRunnerX)/600;
    astronaut(g,back,kSplitGround,heroForSlot(side&1),0,true);
}
// Top bar, the same on both boards: the helmets walk towards the seam (prog 0..52 px each).
template<class G> void splitTop(G *g,int prog0,int prog1) {
    g->fillRect(0,0,128,12,dark);
    g->drawFastHLine(4,7,120,steel); g->drawFastVLine(63,3,8,mint); g->drawFastVLine(64,3,8,mint);
    face(g,4+prog0,4,Hero::Nova); face(g,117-prog1,4,Hero::Echo);
}
// Bottom bar: what MY key does. Held: the square fills and a line runs to the partner.
template<class G> void splitKeyBar(G *g,int me,bool hold) {
    const uint16_t mine=heroColor(heroForSlot(me&1));
    g->fillRect(0,114,128,14,dark);
    if(hold) g->fillRect(0,114,128,2,mine);
    g->drawRect(4,118,9,9,hold?mine:edge);
    if(hold) { g->fillRect(6,120,5,5,mine); g->drawFastHLine(14,122,98,mine); }
    else for(int i=14;i<112;i+=6) g->drawPixel(i,122,edge);
    face(g,116,120,heroForSlot((me&1)^1));
}
// Progress of one runner through sections 1-2 for the top bar.
inline int splitProgress(const coop::SplitCfg &c,int seg,const coop::SplitState &st,int side) {
    if(seg<=0) return 0;
    const int len=c.sec[seg].length, px=st.r[side&1].x/100;
    const int done=(seg-1)*1000+(px<0?0:px>len?len:px)*1000/len;
    return done*52/((coop::kSegments-1)*1000);
}
// What MY runner needs, to be said out loud (the line under the top bar). "" = nothing.
inline const char *splitNeed(const coop::SplitState &st,const coop::SplitSec &S,int me,char *buf,int n) {
    using namespace coop;
    const SplitRunner &q=st.r[me&1];
    const char *pal=heroName(heroForSlot((me&1)^1));
    switch(q.stop) {
        case SS_EDGE: snprintf(buf,n,"ASK %s: HOLD A",pal); return buf;
        case SS_WALL: snprintf(buf,n,"ASK %s: LET GO",pal); return buf;
        case SS_WAIT: snprintf(buf,n,"ASK %s: PRESS A",pal); return buf;
        case SS_FALLEN: return "FELL - BACK TO FLAG";
        case SS_SYNC: snprintf(buf,n,"WAIT FOR %s",pal); return buf;
        case SS_DONE: if(st.r[(me&1)^1].stop==SS_DONE) return ""; snprintf(buf,n,"WAIT FOR %s",pal); return buf;
        default: break;
    }
    if(!q.lit&&splitBridge(q)) {  // on a fading bridge
        const SplitSide &d=S.side[me&1];
        for(int i=0;i<d.n&&i<kMaxThings;++i)
            if(d.t[i].kind==SK_GAP&&q.x>=d.t[i].x*100-600&&q.x<(d.t[i].x+d.t[i].w)*100) { snprintf(buf,n,"%s, HOLD ON!",pal); return buf; }
    }
    return "";
}
// The teaching line in the bottom bar. "" = none.
inline const char *splitHint(const coop::SplitState &st,int me,int seg,char *buf,int n) {
    const char *pal=heroName(heroForSlot((me&1)^1));
    if(seg==0) {
        if(st.r[0].lamp&&st.r[1].lamp) return "";
        if(st.r[(me&1)^1].lamp) { snprintf(buf,n,"YOU LIT %s'S LAMP",pal); return buf; }
        return "HOLD A";
    }
    if(seg==1) { snprintf(buf,n,"HOLD A FOR %s",pal); return buf; }
    return "";
}
}} // namespace ui::relayart
