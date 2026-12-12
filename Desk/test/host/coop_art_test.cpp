// SOURCES:
// Fixed cast identity is independent of device view, chapter, task and pose.
#include <stdint.h>
#include <initializer_list>
#include <string.h>
#include <type_traits>
#include "test_util.h"
#include "../../DeskOS/src/ui/coop_art.h"
namespace {
struct Pixels {
    uint16_t p[128*128]={};
    void drawPixel(int x,int y,uint16_t c){if(x>=0&&x<128&&y>=0&&y<128)p[y*128+x]=c;}
    void fillRect(int x,int y,int w,int h,uint16_t c){for(int j=0;j<h;++j)for(int i=0;i<w;++i)drawPixel(x+i,y+j,c);}
    void fillScreen(uint16_t c){for(auto&v:p)v=c;}
    void drawFastHLine(int x,int y,int w,uint16_t c){fillRect(x,y,w,1,c);}
    void drawFastVLine(int x,int y,int h,uint16_t c){fillRect(x,y,1,h,c);}
    void fillCircle(int x,int y,int r,uint16_t c){for(int j=-r;j<=r;++j)for(int i=-r;i<=r;++i)if(i*i+j*j<=r*r)drawPixel(x+i,y+j,c);}
    void drawLine(int x,int y,int xx,int yy,uint16_t c){int dx=xx>x?xx-x:x-xx,sx=x<xx?1:-1,dy=yy>y?y-yy:yy-y,sy=y<yy?1:-1,e=dx+dy;for(;;){drawPixel(x,y,c);if(x==xx&&y==yy)break;int z=2*e;if(z>=dy)e+=dy,x+=sx;if(z<=dx)e+=dx,y+=sy;}}
    void drawRect(int x,int y,int w,int h,uint16_t c){drawFastHLine(x,y,w,c);drawFastHLine(x,y+h-1,w,c);drawFastVLine(x,y,h,c);drawFastVLine(x+w-1,y,h,c);}
    uint16_t at(int x,int y)const{return p[y*128+x];}
};
}
int main(){
    using namespace ui::relayart;
    static_assert(!std::is_convertible<bool,Hero>::value,"viewer/role bool cannot select a character");
    CHECK(heroForSlot(0)==Hero::Nova);
    CHECK(heroForSlot(1)==Hero::Echo);
    CHECK(!strcmp(heroName(Hero::Nova),"NOVA"));CHECK(!strcmp(heroName(Hero::Echo),"ECHO"));
    Pixels nova,echo;
    astronaut(&nova,32,80,Hero::Nova);astronaut(&echo,32,80,Hero::Echo);
    CHECK_EQ(nova.at(28,64),cyan);CHECK_EQ(echo.at(28,64),amber);
    CHECK_EQ(nova.at(30,61),white);CHECK_EQ(echo.at(30,61),0); // antenna
    CHECK_EQ(nova.at(26,71),0);CHECK_EQ(echo.at(26,71),steel); // backpack
    for(int slot=0;slot<2;++slot)for(int viewer=0;viewer<2;++viewer)for(int pose=0;pose<8;++pose){
        Pixels p;
        // Viewer only determines the YOU label; it cannot affect the hero pixels.
        const bool you=slot==viewer;(void)you;
        astronaut(&p,32,80,heroForSlot(slot),pose%4,pose>=4);
        const Pixels &ref=slot==0?nova:echo;
        bool same_head=true;
        // Helmet ends at foot-10; a raised arm may enter the neck row below it.
        for(int y=60;y<=70;++y)for(int x=27;x<=37;++x)if(p.at(x,y)!=ref.at(x,y))same_head=false;
        CHECK(same_head);
    }
    for(int slot=0;slot<2;++slot){
        Pixels p;builderPortrait(&p,heroForSlot(slot));
        CHECK_EQ(p.at(106,40),slot==0?cyan:amber);
    }
    Pixels unpowered,powered;
    airlock(&unpowered,100,94,false,9);airlock(&powered,100,94,true,9);
    CHECK_EQ(unpowered.at(95,63),edge);CHECK_EQ(powered.at(95,63),mint);
    for(uint32_t t: {0u,300u,900u,1800u,8000u}){
        Pixels p;chapterScene(&p,t,false);
        CHECK_EQ(p.at(105,63),mint); // the same powered airlock throughout transition
    }
    return test_report("coop_art_test");
}
