// SPDX-License-Identifier: MIT
// Render the active ESPHome page; only the ESPHome loop may touch LVGL.
#include <stopwatch_ui.h>
#include <stopwatch_board.h>
#include <lvgl_private.h>
#include "dashboard.h"
#include "watch_ha.h"
#include <lvgl.h>
#include <go_home_guide.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <hal/hal.h>
#include <hal/utils/settings/settings.h>
#include <apps/common/audio/audio.h>
#include <apps/common/key_manager/key_manager.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <miniz.h>
extern const uint8_t art[] asm("_binary_dashboard_bin_start");


namespace dashboard {
namespace {
struct Asset { int w,h,format; unsigned offset,packed,bytes; };
struct Glyph { uint32_t code,offset; uint8_t advance,w,h; int8_t x,y; };
#include <assets/dashboard_data.h>
using namespace ui_data;
static constexpr lv_text_attributes_t text_attributes{};
constexpr int W=watch_config::display_width,H=watch_config::display_height;
constexpr uint32_t guideDurationMs=watch_config::guide_duration;
constexpr unsigned white=0xf5f9ff, muted=0xaab3c1, dark=0x101620, blue=0xadc1ff;
constexpr auto& accent=watch_config::accent_colors;
constexpr auto& modeColor=watch_config::mode_colors;
constexpr Id icons[]={home0,home1,home2,home3,home4,home5,home6,home7,home8};
constexpr auto& names=watch_config::menu_labels;
constexpr auto& modes=watch_config::mode_labels;
constexpr Id symbols[]={ic_snow,ic_sun,ic_drop,ic_auto};
constexpr Id modeSmall[]={sm_snow,sm_sun,sm_drop,sm_auto};
constexpr const char* wind[]={"Auto","Low","Med","High"};
constexpr const char* speeds[]={"25%","50%","75%","100%"};
constexpr int fanLeft=63,fanPitch=85;
constexpr unsigned focusGreen=0x54e395;
constexpr const char* times[]={"15 s","30 s","1 min","Always on"};
constexpr const char* saverTimes[]={"30 s","1 min","30 min","60 min"};
constexpr uint32_t timeoutMs[]={15000,30000,60000,0};
constexpr uint32_t saverMs[]={30000,60000,1800000,3600000};
enum Setting { Brightness,DisplayOff,SaverDelay,Feedback,Wifi,Volume };
constexpr auto& items=watch_config::settings_labels;
enum class Screen { Active,Saver,Off };
enum App { Assist,Music,Setup,Light,AC,Camera,Fan,Alarm,Stopwatch };
struct SettingsList {
    static constexpr int left=60,top=101,width=346,pitch=79,height=3*pitch;
    static constexpr int count=int(std::size(items)),limit=count*pitch-height;
    static constexpr uint32_t snapMs=150;
    int offset=0,from=0,target=0,selected=0;
    uint32_t started=0;
    bool snapping=false;
    int center(int row) const {return top+pitch/2+row*pitch-offset;}
    int nearest() const {return (offset+pitch/2)/pitch*pitch;}
    void moveTo(int pixels);
    void snapTo(int pixels,uint32_t now){
        from=offset;target=std::clamp(pixels,0,limit);started=now;snapping=target!=from;
    }
    void select(int index,uint32_t now);
    void animate(uint32_t now);
};
struct Dial {
    int hour=0,minute=0,second=0; // LVGL angles, 0.1 degree per unit
    int look=0,left=eyeOpen,right=eyeOpen;
};
struct State {
    int app=0,detail=-1,draft=0,level=80,volume=80,timeout=3;
    SettingsList list;
    bool guide=false;
    uint32_t guideStarted=0;
    bool menu=true,editing=false;
    Screen screen=Screen::Active;
    int saverDelay=0;
    Dial dial;
    uint32_t dialStart=0,lastDialRead=0;
    int hour=0,minute=0,shownMinute=-1;
    bool pairing=false,cameraReady=false,frozen=false,setupCard=false;
    bool pairedBefore=false,coverReady=false; // Onboarding only; availability is never persisted.
    watchha::PairInfo pair;

    watchha::View link{};
    int focus=-1,voice=0,playerVolume=-1,light=65,mode=0,targets[4]={24,26,24,25},air=0,speed=0;
    bool paused=false,lit=true,ac=true,swing=false,fan=true;
    uint32_t lastInput=0,imageTime=0,lastTick=0,lastMotion=0,lastPoll=0,phase=0;
    Hal::WifiStatus wifi;
    input::KeyManager keys;
} s;
bool inSettingsList(){return !s.menu&&s.app==Setup&&s.detail<0;}
enum class Axis { Pending,Horizontal,Vertical };
struct Touch {
    bool down=false,block=false,drag=false;
    int x=0,y=0,lastX=0,lastY=0;
    Axis axis=Axis::Pending;
    int firstSelection=0;
} touch;
lv_obj_t *surface=nullptr;
bool initialized=false, active=false;
Hal::TouchPoint pointer;
void setPointer(int x,int y){pointer={1,x,y};}
void releasePointer(){pointer={};}
lv_image_dsc_t sprites[Count]={};
uint8_t *scene=nullptr;
int cached=-1;
tinfl_decompressor* decoder;
static void* psram(size_t n) {return heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);}
static bool decode(int id,uint8_t* out){
    const auto& a=images[id];size_t n=a.packed,bytes=a.bytes;
    tinfl_init(decoder);
    return tinfl_decompress(decoder,art+a.offset,&n,out,out,&bytes,
        TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF)==TINFL_STATUS_DONE && bytes==a.bytes;
}

bool load(int id){
    const auto& a=images[id];
    const bool large=a.w==466;
    if(large && id==cached) return true;
    auto& img=sprites[id];
    if(!large && img.data) return true;
    auto* out=large?scene:static_cast<uint8_t*>(psram(a.bytes));
    if(!out || !decode(id,out)) {
        if(!large) free(out);
        cached=-1;return false;
    }
    img.header.magic=LV_IMAGE_HEADER_MAGIC;img.header.cf=a.format;
    img.header.stride=a.w*(a.format==LV_COLOR_FORMAT_A8?1:2);img.header.w=a.w;img.header.h=a.h;img.data=out;img.data_size=a.bytes;
    if(large) cached=id;
    return true;
}
// Four-bit bitmaps remain in flash. Only the small symbol masks and selected artwork use RAM.
struct FontSet {const Glyph* first;size_t count;};
const Glyph* glyph(const lv_font_t* f,uint32_t cp){
    auto& set=*static_cast<const FontSet*>(f->dsc);
    auto end=set.first+set.count;
    auto it=std::lower_bound(set.first,end,cp,[](const Glyph& g,uint32_t c){return g.code<c;});
    return it!=end && it->code==cp ? it : nullptr;
}
bool metrics(const lv_font_t* f,lv_font_glyph_dsc_t* d,uint32_t cp,uint32_t){
    auto p=glyph(f,cp);if(!p)return false;
    d->adv_w=p->advance;d->box_w=p->w;d->box_h=p->h;d->ofs_x=p->x;d->ofs_y=p->y;
    d->format=LV_FONT_GLYPH_FORMAT_A4;d->gid.index=p->offset;d->is_placeholder=0;return true;
}
const void* bitmap(lv_font_glyph_dsc_t* g,lv_draw_buf_t* buf){
    if(!buf)return nullptr;
    auto src=art+g->gid.index;
    for(unsigned y=0,i=0;y<g->box_h;++y){
        auto row=buf->data+y*buf->header.stride;
        for(unsigned x=0;x<g->box_w;++x,++i)
            row[x]=((src[i/2]>>((i&1)?0:4))&15)*17;
    }
    return buf;
}
const lv_font_t* font(int px){
    static constexpr FontSet sets[]={{g20,std::size(g20)},{g24,std::size(g24)},{g36,std::size(g36)},{g43,std::size(g43)},{g59,std::size(g59)}};
    static lv_font_t fonts[5]={};
    int i=px==20?0:px==24?1:px==36?2:px==43?3:4;
    auto& f=fonts[i];if(!f.dsc){f.get_glyph_dsc=metrics;f.get_glyph_bitmap=bitmap;f.line_height=px*14/10;f.base_line=px/3;f.dsc=&sets[i];}
    return &f;
}
// HTML uses a 466 x 466 viewBox. Center it on the controller's 468-pixel transfer window.
lv_area_t area(int x,int y,int w,int h){return {int32_t(x+1),int32_t(y),int32_t(x+w),int32_t(y+h-1)};}
lv_point_t pt(int x,int y){return {int32_t(x+1),int32_t(y)};}
void dirty(int x=0,int y=0,int w=466,int h=466){
    if(w==466){x=-1;w=W;}
    auto r=area(x,y,w,h);lv_obj_invalidate_area(surface,&r);
}
void SettingsList::moveTo(int pixels){
    pixels=std::clamp(pixels,0,limit);
    if(pixels==offset)return;
    offset=pixels;dirty(left,top,width,height);
}
void SettingsList::select(int index,uint32_t now){
    selected=std::clamp(index,0,count-1);
    // Keep the focus in view even when another key interrupts a running snap.
    snapTo(std::clamp(snapping?target:nearest(),(selected-2)*pitch,selected*pitch),now);
    dirty(left,top,width,height);
}
void SettingsList::animate(uint32_t now){
    if(!snapping)return;
    const uint32_t elapsed=now-started;
    if(elapsed>=snapMs){snapping=false;moveTo(target);return;}
    // Time-based ease-out; a slow frame does not change the final alignment.
    const float remaining=1.f-float(elapsed)/snapMs;
    moveTo(target+int(lroundf((from-target)*remaining*remaining)));
    if(offset==target)snapping=false;
}
std::string value(int n,const char* unit="%"){return std::to_string(n)+unit;}
std::string target(){return value(s.targets[s.mode],"°C");}
std::string timeText(int hour,int minute){char buf[20];snprintf(buf,sizeof buf,"%02d:%02d",hour,minute);return buf;}
const char* wifiState(){return !s.wifi.enabled?"Off":s.wifi.connected?"Connected":s.wifi.mode==Hal::WifiMode::ConfigAp?"Setup":s.wifi.mode==Hal::WifiMode::Error?"Failed":"Connecting";}
bool configured(int app){
    return app==Setup || app==Alarm || app==Stopwatch || (s.link.online && (s.link.state.available&(1<<app)));
}
std::string endpoint(){return s.wifi.ipAddress.empty()?"Getting IP…":s.wifi.ipAddress+":"+std::to_string(watchha::port);}
void endPairing(){watchha::closePairing();s.pairing=false;s.pair={};}
void refreshPairing(){
    auto info=watchha::pairingInfo();
    if(info==s.pair)return;
    s.pair=info;s.pairing=info.stage!=watchha::PairStage::Closed;
    if(touch.down)touch={false,true};
    if(!s.pairing)s.lastInput=s.lastTick; // same time base as the idle check in update()
    dirty();
}
bool available(){return s.link.online && (s.link.state.available & (1<<s.app));}
// The speaker supplies a sample clock, not word timestamps. Assign a share
// of the utterance to each word, allowing for punctuation and mixed scripts.
struct ReplyLine {
    static constexpr int width=360;
    struct Word {std::string text;int x,w,endMs;};
    std::vector<Word> words;
    int pixels=0,duration=0,offset=0,current=-1;
    uint32_t last=0;
    void layout(const std::string& str,uint32_t now){
        words.clear();pixels=duration=offset=0;current=-1;last=now;
        const auto *f=font(24);
        for(uint32_t i=0;i<str.size();){
            const uint32_t start=i;
            auto cp=lv_text_encoded_next(str.c_str(),&i);
            if(cp<=32){if(pixels)pixels+=lv_font_get_glyph_width(f,' ',0);continue;}
            int ms=210;
            if(cp<128){
                // Bound unbroken URLs too; keep each draw within LVGL's coordinate range.
                while(i<str.size() && i-start<13 && str[i]>' ' && uint8_t(str[i])<128)++i;
                ms=165+int(i-start)*46;
            }
            auto word=str.substr(start,i-start);
            if(strchr(".!?",word.back()) || word=="。" || word=="！" || word=="？")ms+=280;
            else if(strchr(",;:",word.back()) || word=="，" || word=="、")ms+=135;
            int w=lv_text_get_width(word.c_str(),word.size(),f,&text_attributes);
            duration+=ms;words.push_back({std::move(word),pixels,w,duration});pixels+=w;
        }
    }
    void advance(const watchha::View& link,uint32_t now){
        if(words.empty())return;
        const uint32_t dt=std::min<uint32_t>(now-last,100);last=now;
        const int old=current,oldOffset=offset;
        int target=0;
        const int limit=std::max(0,pixels-width);
        if(link.spoken){
            // Until end-of-stream, incoming bytes are NOT the total length.
            // Recalibrate with the final duration, without ever jumping back.
            int ms=link.totalSpeech?int(uint64_t(link.spoken)*duration/link.totalSpeech):int(link.spoken/16);
            if(!link.busy)ms=duration;
            current=std::max(0,current);
            while(current+1<int(words.size()) && words[current].endMs<=ms)++current;
            const auto& word=words[current];
            const int start=current?words[current-1].endMs:0;
            const float fraction=std::clamp(float(ms-start)/(word.endMs-start),0.f,1.f);
            target=std::clamp(word.x+int(word.w*fraction)-width/2,0,limit);
        }else if(!link.busy || link.audioFailed){
            // Text-only reply: still reveal the entire line without touch input.
            target=limit;
        }
        if(target>offset){
            const int step=link.spoken && !link.audioFailed?std::max(1,int((target-offset)*std::min(1.f,dt/135.f))):std::max(1,int(dt/14));
            offset=std::min(target,offset+step);
        }
        if(current!=old || offset!=oldOffset)dirty(51,322,364,40);
    }
} replyLine;
void syncState(bool force=false){
    auto link=watchha::read();
    // Meter and PCM clock changes only need the small animated regions.
    s.link.micLevel=link.micLevel;
    if(link.state.reply!=s.link.state.reply)replyLine.layout(link.state.reply,s.lastTick);
    if(bool(link.spoken)==bool(s.link.spoken))s.link.spoken=link.spoken;
    s.link.totalSpeech=link.totalSpeech;
    bool changed=link!=s.link;
    if(link.state.binding!=s.link.state.binding||!(link.state.available&32)||!link.online)s.cameraReady=false;
    if(link.state.artRevision!=s.link.state.artRevision || !link.online || !(link.state.available&2))s.coverReady=false;
    if(link.online && link.state.binding && !s.pairedBefore){
        s.pairedBefore=true;
        Settings("native_ha",true).SetInt("bound",0); // Also accept older nonnegative masks at boot.
    }
    const bool wasAvailable=configured(s.app);
    if(touch.drag && !s.menu && (s.app==Music||s.app==Light) &&
       (link.state.binding!=s.link.state.binding || !link.online || !(link.state.available&(1<<s.app))))touch={false,true};
    s.link=link;
    if(s.menu && !s.editing && s.screen==Screen::Active && wasAvailable!=configured(s.app))dirty(220,326,26,26);
    if(!changed&&!force)return;
    const auto& data=link.state;
    if(!link.busy && link.online && !touch.drag){
        s.paused=!data.playing;s.playerVolume=data.volume;
        s.lit=data.lit;if(data.brightness)s.light=std::min(100,int(data.brightness));
        s.fan=data.fan;if(data.speed)s.speed=std::clamp(int(data.speed)-1,0,3);
        s.ac=data.ac;s.air=std::min(3,int(data.wind));s.swing=data.swing;
        if(data.mode<4){
            if(s.menu||s.app!=AC||s.detail<0||data.ac)s.mode=data.mode;
            if(data.temp)s.targets[data.mode]=std::clamp(int(data.temp),16,30);
        }

    }
    if(!s.menu&&s.app==Assist){s.voice=link.recording?1:link.failed?4:!data.reply.empty()?3:link.busy?(link.starting?5:2):0;}
    if(s.screen==Screen::Active && !s.menu && s.app!=Setup)dirty();
}
void command(watchha::Op op,int v=0){
    if(!watchha::send(op,v,s.mode))syncState(true);
    else s.link.busy=true;
}
struct Paint {
    lv_layer_t* ctx;
    bool visible(const lv_area_t& r){return lv_area_is_on(&r,&ctx->_clip_area);}
    void box(int x,int y,int w,int h,int radius,unsigned color,int opacity=255,unsigned border=0,int stroke=0){
        auto r=area(x,y,w,h);if(!visible(r))return;
        lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=lv_color_hex(color);d.bg_opa=opacity;d.radius=radius;
        if(stroke){d.border_color=lv_color_hex(border);d.border_width=stroke;d.border_opa=255;}
        lv_draw_rect(ctx,&d,&r);
    }
    void dot(int x,int y,int r,unsigned color,int opa=255){box(x-r,y-r,2*r,2*r,r,color,opa);}
    void text(int x,int y,const std::string& str,int px=24,unsigned color=white,int align=0,int width=440){
        auto f=font(px);auto r=area(x-(align==0?width/2:align>0?width:0),y-f->line_height/2,width,f->line_height);
        if(!visible(r))return;
        lv_draw_label_dsc_t d;lv_draw_label_dsc_init(&d);d.font=f;d.color=lv_color_hex(color);
        d.align=align<0?LV_TEXT_ALIGN_LEFT:align>0?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_CENTER;
        d.text=str.c_str();d.text_local=1;lv_draw_label(ctx,&d,&r);
    }
    void response(unsigned c){
        auto& line=replyLine;
        const auto original=ctx->_clip_area;
        lv_area_t clip,viewport=area(233-line.width/2,323,line.width,38);
        if(!lv_area_intersect(&clip,&original,&viewport))return;
        ctx->_clip_area=clip;
        int left=233-std::min(line.width,line.pixels)/2-line.offset;
        for(int i=0;i<int(line.words.size());++i){
            auto& word=line.words[i];int x=left+word.x;
            if(x+word.w<53)continue;
            if(x>=413)break;
            bool reading=s.link.busy && line.current>=0;
            text(x,342,word.text,24,!reading?white:i==line.current?c:i<line.current?muted:white,-1,word.w+4);
        }
        ctx->_clip_area=original;
    }
    void oneLine(int y,std::string str,int px,int width,unsigned color=white){
        auto fits=[&](){return lv_text_get_width(str.c_str(),str.size(),font(px),&text_attributes)<=width;};
        if(!fits()){
            do{str.pop_back();}while(!str.empty() && lv_text_get_width(str.c_str(),str.size(),font(px),&text_attributes)>width-24);
            str+="...";
        }
        text(233,y,str,px,color);
    }
    void image(int id,int x,int y,unsigned color=white,int opacity=255,int angle=0,int pivotY=-1){
        const auto& a=images[id];if(pivotY<0)pivotY=a.h/2;
        auto r=area(x-a.w/2,y-pivotY,a.w,a.h);
        // A rotated hand can extend beyond the untransformed strip; LVGL clips after rotation.
        if((!angle&&!visible(r))||!load(id))return;
        lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);d.opa=opacity;d.recolor=lv_color_hex(color);
        d.rotation=angle;d.pivot={int32_t(a.w/2),int32_t(pivotY)};d.antialias=1;
        {d.src=&sprites[id];lv_draw_image(ctx,&d,&r);}
    }
    void btn(int x,int y,int icon,bool on,unsigned color,int r=31){
        box(x-r,y-r,2*r,2*r,r,on?color:0x222831,255,on?color:0x3c4249,1);
        image(icon,x,y,on?dark:white);
    }
    void pill(int x,int y,int width,const char* label,bool on,unsigned color,int height=52){
        box(x-width/2,y-height/2,width,height,height/2,on?color:0x222831,255,on?color:0x393e47,1);
        text(x,y,label,20,on?dark:white);
    }
    void outline(int x,int y,int w,int h,int radius){box(x,y,w,h,radius,0,0,focusGreen,3);}
    void toggle(int y,const char* label,bool on){
        box(60,y-42,346,84,32,white,22,0x363b47,1);text(91,y,label,24,white,-1,205);
        box(298,y-21,76,42,21,on?blue:0x454b55);dot(on?353:319,y,17,on?0x152036:white);
    }
    void grid(int active,const char* const* labels,bool ac=false){
        unsigned c=ac?accent[AC]:blue;
        for(int i=0;i<4;i++){
            int x=154+i%2*158,y=165+i/2*132;bool on=i==active;
            box(x-74,y-61,148,122,32,on?c:white,on?54:22,on?c:0x383c46,1);
            if(s.focus==i)outline(x-74,y-61,148,122,32);
            image(ac?symbols[i]:ic_clock,x,y-17,on?c:muted);text(x,y+30,labels[i],20,on?white:muted);
        }
    }
    void setupGuide(){
        const bool ap=s.wifi.mode==Hal::WifiMode::ConfigAp;
        const bool connected=s.wifi.connected;
        const unsigned color=connected?0x78eab5:accent[Assist];
        dot(233,100,50,connected?0x0d2c24:0x0c2434);image(ic_wifi,233,100,color);
        text(233,181,connected?"Wi-Fi connected":ap?"Set up Wi-Fi":wifiState(),24,color);
        if(connected){
            text(233,229,"Watch IP and port",20,muted);
            text(233,267,endpoint(),24);
            text(233,313,"In Home Assistant, add",20);
            text(233,345,"ESPHome",20,color);
            text(233,380,"Settings › Wi-Fi › ESPHome",20,muted);
        }else if(ap){
            text(233,227,"1. Join the hotspot",20,muted);
            text(233,263,s.wifi.apSsid,24);
            text(233,318,"2. Open in your browser",20,muted);
            text(233,356,s.wifi.apUrl,24);
        }else{
            text(233,247,s.wifi.mode==Hal::WifiMode::Error?"Restart watch for setup":"Looking for saved Wi-Fi…");
            text(233,302,"Settings › Wi-Fi",20,muted);
        }
    }
    void pairPage(){
        using Stage=watchha::PairStage;
        const auto stage=s.pair.stage;
        text(233,62,"ESPHome",24,blue);
        text(233,114,endpoint(),20,muted);
        const bool online=stage==Stage::Online,expired=stage==Stage::Expired;
        image(online?ic_check:ic_wifi,233,184,online?0x78eab5:blue);
        if(online){
            text(233,244,"HA connected",24,0x78eab5);
            text(233,288,"Set Entity IDs in Home Assistant",20);
            text(233,327,"Allow actions for controls",20,muted);
        }else if(expired || stage==Stage::Linked){
            text(233,244,expired?"Setup timed out":"HA offline",24,blue);
            text(233,291,expired?"Restart watch to try again":"Check Home Assistant",20);
            text(233,327,expired?"15 min from power on":"Waiting to reconnect",20,muted);
        }else{
            text(233,243,"Open Home Assistant",24);
            text(233,285,"Devices & services > ESPHome",20,blue);
            text(233,325,"Add M5Stack StopWatch",20);
        }
        text(233,390,"Done",20,muted);
    }
    void home(){
        image(icons[s.app],233,218);image(ic_left,35,233);image(ic_right,431,233);
    }
    void dial(){
        int minimum=s.detail==Brightness?5:0;int q=(s.draft-minimum)*270/(100-minimum);
        auto center=pt(233,233);lv_draw_arc_dsc_t d;lv_draw_arc_dsc_init(&d);d.width=15;d.rounded=true;
        d.color=lv_color_hex(0x282e3a);d.center=center;d.radius=211;d.start_angle=135;d.end_angle=405;lv_draw_arc(ctx,&d);
        if(q){d.color=lv_color_hex(blue);d.end_angle=135+q;lv_draw_arc(ctx,&d);}
        lv_draw_line_dsc_t l;lv_draw_line_dsc_init(&l);l.width=3;l.round_start=l.round_end=true;
        for(int i=0;i<=36;i++){
            float rad=(135+7.5f*i)*0.017453293f;int len=i%3?177:170;
            float a=cosf(rad),b=sinf(rad);auto start=pt(233+184*a,233+184*b),end=pt(233+len*a,233+len*b);
            l.color=lv_color_hex(i*270<=q*36?blue:0x515663);l.p1=lv_point_to_precise(&start);l.p2=lv_point_to_precise(&end);lv_draw_line(ctx,&l);
        }
        float angle=(135+q)*0.017453293f;
        dot(233+203*cosf(angle),233+203*sinf(angle),11,white);
        text(233,94,items[s.detail],24,blue);image(s.detail==Volume?ic_sound:ic_sun,233,152,blue);
        text(233,231,value(s.draft),59);btn(233,325,ic_check,true,blue,37);text(233,405,"Tap to confirm",20,muted);
    }
    void settings(){
        const auto& b=GetHAL().getButtonConfig();
        switch(s.detail){
        case -1:{
            text(233,57,"Settings",24,blue);
            // Keep the heading fixed. Draw partial rows at both edges of the viewport.
            const auto& list=s.list;
            const auto viewport=area(list.left,list.top,list.width,list.height);
            const auto original=ctx->_clip_area;lv_area_t clip;
            if(!lv_area_intersect(&clip,&original,&viewport))break;
            ctx->_clip_area=clip;
            for(int i=0;i<list.count;i++){
                const int y=list.center(i);
                if(y+32<clip.y1||y-33>clip.y2)continue;
                const bool selected=i==list.selected;
                box(list.left,y-33,list.width,66,25,white,22,selected?focusGreen:0x333944,selected?3:1);
                if(y+17<clip.y1||y-17>clip.y2)continue;
                std::string val;
                switch(i){
                case Brightness:val=value(s.level);break;
                case DisplayOff:val=times[s.timeout];break;
                case SaverDelay:val=saverTimes[s.saverDelay];break;
                case Feedback:val=b.sfxEnabled?(b.vibrateEnabled?"Both":"Sound"):(b.vibrateEnabled?"Vibration":"Off");break;
                case Wifi:val=wifiState();break;
                case Volume:val=value(s.volume);break;
                }
                text(86,y,items[i],24,white,-1,164);text(379,y,val+"  ›",20,muted,1,160);
            }
            ctx->_clip_area=original;break;}
        case Brightness:case Volume:dial();break;
        case DisplayOff:case SaverDelay:
            text(233,57,items[s.detail],24,blue);
            if(s.detail==SaverDelay)grid(s.saverDelay,saverTimes);else grid(s.timeout,times);
            text(233,405,"Tap to save",20,muted);break;
        case Feedback:text(233,57,items[Feedback],24,blue);toggle(151,"Button sound",b.sfxEnabled);toggle(255,"Vibration",b.vibrateEnabled);pill(233,361,162,"Test",true,blue,60);
            if(s.focus==2)outline(149,328,168,66,33);
            else if(s.focus>=0)outline(60,109+s.focus*104,346,84,32);
            break;
        case Wifi:{
            if(s.pairing){pairPage();break;}
            text(233,57,items[Wifi],24,blue);toggle(133,"Wi-Fi",s.wifi.enabled);
            if(s.focus==0 || (s.focus==1&&!s.wifi.connected))outline(60,91,346,84,32);
            else if(s.focus==1)outline(132,348,202,58,29);
            if(!s.wifi.enabled){image(ic_wifi,233,255,muted);text(233,330,"Wi-Fi is off",24,muted);break;}
            bool ap=s.wifi.mode==Hal::WifiMode::ConfigAp;
            text(233,217,ap?"Join this hotspot":wifiState(),24,blue);
            std::string net=ap?s.wifi.apSsid:s.wifi.ssid;
            if(net.size()>24||net.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_- .")!=std::string::npos) net=ap?"M5StopWatch":"Wi-Fi";
            text(233,268,net,20);if(ap)text(233,319,s.wifi.apUrl,20,muted);
            else if(s.wifi.connected)text(233,316,endpoint(),24,0x78eab5);
            if(s.wifi.mode==Hal::WifiMode::Error) text(233,319,"Restart watch for setup",20,muted);
            if(ap) text(233,374,"Open this URL in a browser",20,blue);
            else if(s.wifi.connected)pill(233,377,196,s.link.online?"HA connected":"ESPHome",true,blue);
            break;}
        }
    }
    void render(){
        box(-1,0,W,H,0,0);
        if(s.guide){
            // Use the stock guide stored in flash.
            constexpr auto& src=stopwatch_assets::go_home_guide;
            static_assert(src.format==mcui::render::PixelFormat::kRgb565Swapped && src.stride_bytes==2*src.width);
            static lv_image_dsc_t guide{};
            guide.header.magic=LV_IMAGE_HEADER_MAGIC;guide.header.stride=2*src.width;guide.header.cf=LV_COLOR_FORMAT_RGB565;guide.header.w=src.width;guide.header.h=src.height;
            guide.data=scene;guide.data_size=src.stride_bytes*src.height;
            auto r=area((466-src.width)/2,(H-src.height)/2,src.width,src.height);
            lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);
            if(visible(r)){d.src=&guide;lv_draw_image(ctx,&d,&r);}
            return;
        }
        if(s.screen==Screen::Saver){
            if(s.setupCard){setupGuide();return;}
            const auto& d=s.dial;
            image(noirFace,233,233);
            image(d.left,205+d.look,300);
            image(d.right,261+d.look,300);
            image(noirHour,233,233,white,255,d.hour,230);
            image(noirMinute,233,233,white,255,d.minute,230);
            image(noirSecond,233,233,white,255,d.second,230);
            return;
        }
        if(s.editing){
            text(233,64,"Set time",24,blue);text(233,212,timeText(s.hour,s.minute),59);
            for(int x:{145,321}){btn(x,130,ic_plus,false,blue);btn(x,296,ic_minus,false,blue);}
            btn(233,386,ic_check,true,blue,34);return;
        }
        if(s.menu){home();return;}
        unsigned c=s.app==AC&&s.detail>=0?modeColor[s.mode]:accent[s.app];
        if(s.app==Setup||(available()&&(s.app==Light||s.app==AC||s.app==Fan||s.app==Music))){
            lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=lv_color_mix(lv_color_hex(c),lv_color_hex(0x03050b),28);
            d.bg_grad.dir=LV_GRAD_DIR_VER;d.bg_grad.stops[0].color=d.bg_color;d.bg_grad.stops[1].color=lv_color_hex(0x020306);
            auto r=area(-1,0,W,H);lv_draw_rect(ctx,&d,&r);
        }
        if(s.app!=Setup&&!available()){
            image(icons[s.app],233,171);text(233,306,!s.link.online?"HA offline":s.app==Assist?"Assist disconnected":(s.link.state.bound&(1<<s.app))?"Entity unavailable":"No entity linked",24,c);
            text(233,354,!s.link.online?"Settings › Wi-Fi › ESPHome":s.app==Assist?"Check HA voice assistants":"Check entity settings in HA",20,muted);return;
        }
        const auto& ha=s.link.state;
        switch(s.app){
        case Setup: settings();break;
        case Assist:{
            image(orb,233,233);text(233,57,"HA Bot",24,c);
            for(int i=0;i<17;i++){
                int n=6+68*(.5f+.5f*cosf((i-8.5f)*.72f))*sinf(3.141593f*i/17)*(.72f+.28f*sinf(i*.87f+s.phase*.009f));
                if(s.voice==1)n=4+(n-4)*s.link.micLevel/100;
                box(175+i*7,202-n/2,5,n,3,white);
            }
            if(s.voice==3){
                response(c);
                const char* status=s.link.audioFailed?"TTS unavailable":!s.volume?"Volume is zero":
                    !s.link.spoken?(s.link.busy?"Loading audio...":"No audio from HA"):nullptr;
                if(status){
                    box(115,281,236,34,17,0x07101b,232);
                    text(233,298,status,20,0xffcf86);
                }
                if(s.link.busy){
                    for(int j=-1;j<=1;j++)dot(233+16*j,405,4,c,140+int(110*sinf(s.phase*.006f-j)));
                }else btn(233,406,ic_mic,true,c);
                break;
            }
            const char* replies[]={"Tap to talk","Listening…","Processing…","",ha.voiceError[0]?ha.voiceError:"Assist unavailable","Starting..."};
            if(s.voice==4&&ha.voiceCode[0]){
                box(32,293,402,32,16,0x07101b,237);
                oneLine(309,ha.voiceCode,20,394,0xc5d8ea);
            }
            oneLine(342,replies[s.voice],s.voice==4?20:24,360,s.voice==4?0xff9b9b:white);btn(233,406,ic_mic,true,c);break;}
        case Music:{
            if(s.coverReady && !ha.localMusic){
                constexpr int size=watchha::coverSide;
                static lv_image_dsc_t art{};art.header.magic=LV_IMAGE_HEADER_MAGIC;art.header.stride=2*size;art.header.cf=LV_COLOR_FORMAT_RGB565;art.header.w=art.header.h=size;
                art.data=scene;art.data_size=size*size*2;
                auto r=area(233-size/2,116-size/2,size,size);
                lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);{d.src=&art;lv_draw_image(ctx,&d,&r);}
            }else image(home1,233,114);
            oneLine(220,ha.title[0]?ha.title:"Music",24,385);
            oneLine(252,ha.artist[0]?ha.artist:(s.paused?"Paused":"Playing"),20,365,muted);
            if(ha.musicStatus[0])oneLine(330,ha.musicStatus,20,370,muted);
            if(s.playerVolume>=0){
                const int end=114+s.playerVolume*224/100;
                image(ic_sound,74,301,c);box(114,296,224,10,5,0x393541);
                if(end>114)box(114,296,end-114,10,5,c);
                dot(end,301,12,white);text(385,301,value(s.playerVolume),20,c,0,70);
            }else text(233,301,"Volume unavailable",20,muted);
            if(!ha.localMusic)btn(132,387,ic_prev,false,c);
            btn(233,387,s.paused?ic_play:ic_pause,true,c,43);
            if(!ha.localMusic)btn(334,387,ic_next,false,c);
            break;}
        case Light:{
            text(233,57,"Light",24,c);unsigned tint=s.lit?c:0x79808a;
            if(s.lit)for(int r=88;r>=42;r-=8)dot(158,190,r,0xffad37,3+s.light/9);
            image(lamp,158,190,white,s.lit?133+s.light*122/100:80);
            text(158,303,s.lit?value(s.light):"Off",43,tint);
            box(282,104,86,247,43,white,28,0x4c4946,1);int y=292-(s.light-1)*181/99;
            box(289,y,72,344-y,32,tint);box(307,y+20,36,6,3,0x211908,140);
            text(233,405,s.lit?"Tap lamp to turn off":"Tap lamp to turn on",20,muted);break;}
        case AC:{
            if(s.detail<0){text(233,57,"AC mode",24,c);grid(s.mode,modes,true);
                text(233,405,s.ac?std::string(modes[s.mode])+"   ·   "+target():"AC off",20,muted);break;}
            image(modeSmall[s.mode],184,56,c);text(255,56,modes[s.mode],24,c);
            text(233,130,target(),43,s.ac?c:0x79808a);btn(117,130,ic_minus,false,c);btn(349,130,ic_plus,false,c);
            image(ic_wind,139,218,c);text(252,218,s.ac?std::string("Fan · ")+wind[s.air]:"Off");
            for(int i=0;i<4;i++)pill(103+87*i,281,79,wind[i],i==s.air,c);
            pill(180,363,115,s.swing?"Swing on":"Swing off",s.swing,c,54);btn(318,363,ic_power,s.ac,c,30);break;}
        case Camera:{
            if(s.cameraReady){
                static lv_image_dsc_t live{};live.header.magic=LV_IMAGE_HEADER_MAGIC;live.header.stride=2*466;live.header.cf=LV_COLOR_FORMAT_RGB565;live.header.w=live.header.h=466;
                live.data=scene;live.data_size=466*466*2;
                auto r=area(0,0,466,466);lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);{d.src=&live;lv_draw_image(ctx,&d,&r);}
                box(148,44,170,44,22,0,162);dot(172,66,6,0x77ebad);text(244,66,s.frozen?"Paused":"Camera",20);
            }else text(233,233,s.link.failed?"Camera unavailable":"Loading image…");break;}
        case Fan:{
            text(233,57,s.fan?"Fan":"Fan off",24,s.fan?c:muted);
            dot(233,170,93,s.fan?0x38695f:0x454b55);dot(233,170,90,0x101e23);
            image(rotor,233,170,white,s.fan?255:82,s.phase%3600);dot(233,170,18,s.fan?white:muted);dot(233,170,16,0x1c3036);
            for(int i=0;i<4;i++)pill(fanLeft+fanPitch/2+fanPitch*i,309,78,speeds[i],s.speed==i,c);
            dot(233,396,41,0x0c181e);dot(233,396,37,s.fan?white:0x85919c);dot(233,396,35,s.fan?c:0x202630);
            image(ic_power,233,396,s.fan?0x103034:white);break;}
        }
        if(s.app!=Setup&&s.app!=Assist&&s.app!=Camera&&s.link.failed){box(112,193,242,74,25,0x441d21,250);text(233,230,"Action failed",24,white);}
    }
};
void feedback(){
    const auto& b=GetHAL().getButtonConfig();
    if(b.vibrateEnabled)GetHAL().vibrate(20,60);
    if(b.sfxEnabled && s.volume)audio::play_tone(810,.035f);
}
void restore(){GetHAL().setBackLightBrightness(!s.menu && s.app==Setup && s.detail==Brightness?s.draft:s.level);}
void back(){
    s.focus=-1;
    if(s.pairing){endPairing();dirty();return;}
    if(s.editing)s.editing=false;
    else if(s.detail>=0)s.detail=-1;
    else {s.menu=true;s.detail=-1;s.voice=0;s.list={};}
    watchha::page(s.menu?255:s.app);syncState(true);restore();dirty();
}
void step(int n){s.app=(s.app+n+9)%9;dirty(128,115,210,237);dirty(96,358,274,76);}
int gridIndex(int x,int y){
    if(x<80||x>386||y<104||y>358||abs(x-233)<5||abs(y-231)<5)return -1;
    return (x>233)+2*(y>231);
}
bool hit(int x,int y,int cx,int cy,int r){return (x-cx)*(x-cx)+(y-cy)*(y-cy)<=r*r;}
void setSpeed(int index,uint32_t now){
    s.speed=(index+4)%4;s.fan=true;s.lastMotion=now;
    command(watchha::Speed,(s.speed+1)*25);
}
void changeTemperature(int direction){
    int& n=s.targets[s.mode];
    int next=std::clamp(n+direction,16,30);
    if(next!=n){n=next;command(watchha::Target,n);}
}
void navigate(int direction,uint32_t now){
    if(s.editing){
        int total=(s.hour*60+s.minute+direction+1440)%1440;
        s.hour=total/60;s.minute=total%60;
    }else if(s.menu){step(direction);return;}
    else if(inSettingsList()){s.list.select(s.list.selected+direction,now);return;}
    else if(s.app==Setup){
        if(s.pairing)return;
        switch(s.detail){
        case Brightness:case Volume:
            s.draft=std::clamp(s.draft+direction*5,s.detail==Brightness?5:0,100);
            if(s.detail==Brightness)restore();
            break;
        case DisplayOff:case SaverDelay:s.focus=(s.focus+direction+4)%4;break;
        case Feedback:s.focus=(s.focus+direction+3)%3;break;
        case Wifi:s.focus=s.wifi.connected?1-std::clamp(s.focus,0,1):0;break;
        }
    }else if(available()){
        switch(s.app){
        case Assist:if(!s.link.busy){command(watchha::Speak);syncState(true);}break;
        case Music:if(!s.link.state.localMusic)command(direction<0?watchha::Previous:watchha::Next);break;
        case Light:{
            const int level=std::clamp((s.lit?s.light:0)+5*direction,0,100);
            if(level==0){if(s.lit){s.lit=false;command(watchha::LightPower,0);}}
            else if(!s.lit||s.light!=level){s.lit=true;s.light=level;command(watchha::Dim,level);}
            break;}
        case AC:
            if(s.detail<0)s.focus=((s.focus<0?s.mode:s.focus)+direction+4)%4;
            else changeTemperature(direction);
            break;
        case Camera:if(s.cameraReady){s.frozen=direction<0;watchha::pauseCamera(s.frozen);s.imageTime=now;}break;
        case Fan:setSpeed(s.speed+direction,now);break;
        default:break;
        }
    }
    dirty();
}
const char* tap(int x,int y,uint32_t now){
    auto& hal=GetHAL();int i=gridIndex(x,y);
    if(s.pairing){
        if(abs(x-233)<100 && abs(y-390)<31){endPairing();dirty();}
        return nullptr;
    }
    if(s.editing){
        if(hit(x,y,233,386,45)){
            if(hal.setTimeHms({uint8_t(s.hour),uint8_t(s.minute),0})){s.editing=false;s.shownMinute=s.hour*60+s.minute;}
        }else for(int sign:{1,-1}){
            int cy=sign>0?130:296;
            if(hit(x,y,145,cy,40))s.hour=(s.hour+sign+24)%24;
            if(hit(x,y,321,cy,40))s.minute=(s.minute+sign+60)%60;
        }
        dirty();return nullptr;
    }
    if(s.menu){
        if(hit(x,y,233,37,56)){s.editing=true;s.hour=s.shownMinute/60;s.minute=s.shownMinute%60;dirty();return nullptr;}
        if(hit(x,y,35,233,48)){step(-1);return nullptr;}
        if(hit(x,y,431,233,48)){step(1);return nullptr;}
        if(abs(x-233)>105||abs(y-218)>105)return nullptr;
        if(s.app==Alarm)return "AlarmClock";
        if(s.app==Stopwatch)return "Stopwatch";
        s.menu=false;s.focus=-1;s.frozen=false;s.list={};s.detail=-1;s.lastMotion=now;s.phase=0;s.wifi=hal.getWifiStatus();s.volume=hal.getSpeakerVolume();s.coverReady=s.cameraReady=false;watchha::page(s.app);syncState(true);dirty();return nullptr;
    }
    if(s.app!=Setup&&!available())return nullptr;
    switch(s.app){
    case Setup:
        if(s.detail<0){
            const auto& list=s.list;
            if(x<list.left||x>=list.left+list.width||y<list.top||y>=list.top+list.height)break;
            const int row=(y-list.top+list.offset)/list.pitch;
            if(row<list.count && abs(list.center(row)-y)<=33){
                s.list.selected=s.detail=row;s.draft=row==Brightness?s.level:s.volume;
                s.focus=row==DisplayOff?s.timeout:row==SaverDelay?s.saverDelay:0;
            }
        }else if(s.detail==SaverDelay && i>=0){
            stopwatch::screensaver.store(i);s.detail=-1;
        }else if(s.detail==DisplayOff && i>=0){
            stopwatch::screen_off.store(i);s.detail=-1;
        }else if(s.detail==Feedback){
            auto b=hal.getButtonConfig();
            if(x>=60&&x<=406&&(abs(y-151)<=42||abs(y-255)<=42)){
                s.focus=y<203?0:1;
                if(y<203)b.sfxEnabled=!b.sfxEnabled;else b.vibrateEnabled=!b.vibrateEnabled;
                hal.setButtonConfig(b,true);
            }else if(abs(y-361)<=30&&abs(x-233)<=81)s.focus=2;
        }else if(s.detail==Wifi && x>=60&&x<=406&&abs(y-133)<=42){
            s.focus=0;hal.setWifiEnabled(!s.wifi.enabled,true);s.wifi=hal.getWifiStatus();
        }else if(s.detail==Wifi && s.wifi.connected && abs(y-373)<35 && abs(x-233)<104){
            s.focus=1;if(watchha::beginPairing())refreshPairing();
        }else if((s.detail==Brightness||s.detail==Volume)&&hit(x,y,233,325,44)){
            if(s.detail==Brightness){s.level=s.draft;hal.setBackLightBrightness(s.level,true);}
            else {s.volume=s.draft;hal.setSpeakerVolume(s.volume,true);if(s.volume)audio::play_tone(690,.12f);}
            s.detail=-1;
        }
        break;
    case Assist:
        if(!s.link.busy&&(hit(x,y,233,202,125)||hit(x,y,233,406,38))){command(watchha::Speak);syncState(true);}break;
    case Music:
        if(hit(x,y,233,387,47)){command(watchha::Play,s.paused);s.paused=!s.paused;}
        else if(!s.link.state.localMusic&&hit(x,y,132,387,40))command(watchha::Previous);
        else if(!s.link.state.localMusic&&hit(x,y,334,387,40))command(watchha::Next);
        break;
    case Light:if(hit(x,y,158,190,92)){s.lit=!s.lit;command(watchha::LightPower,s.lit);}break;
    case AC:
        if(s.detail<0){if(i>=0){s.focus=-1;s.detail=s.mode=i;s.ac=true;command(watchha::AcMode,i);}}
        else if(hit(x,y,117,130,38)||hit(x,y,349,130,38)){
            changeTemperature(x>233?1:-1);
        }else if(abs(y-281)<=29 && x>=60 && x<408){s.air=(x-60)/87;command(watchha::Wind,s.air);}
        else if(abs(y-363)<=30&&abs(x-180)<=61){s.swing=!s.swing;command(watchha::Swing,s.swing);}
        else if(hit(x,y,318,363,37)){s.ac=!s.ac;command(watchha::AcPower,s.ac);}
        break;
    case Fan:
        if(hit(x,y,233,396,45)){s.fan=!s.fan;command(watchha::FanPower,s.fan);}
        else if(abs(y-309)<=29 && x>=fanLeft && x<fanLeft+4*fanPitch)setSpeed((x-fanLeft)/fanPitch,now);
        s.lastMotion=now;break;
    }
    dirty();return nullptr;
}
void adjust(int x,int y){
    if(s.app==Music){
        const int level=std::clamp(int(lroundf((x-114)*100.f/224)),0,100);
        if(level!=s.playerVolume){s.playerVolume=level;dirty(95,276,331,50);}
    }else if(s.app==Light){
        int n=std::clamp(int(lroundf(1+99.f*(318-y)/181)),1,100);
        if(n==s.light && s.lit)return;
        s.lit=true;s.light=n;dirty(62,95,315,261);dirty(145,382,176,46);
    }else{
        float deg=atan2f(x-233,233-y)*57.29578f;if(fabsf(deg)>155)return;
        int low=s.detail==Brightness?5:0;
        int n=std::clamp(int(lroundf(low+(100-low)*(deg+135)/270)),low,100);
        if(n==s.draft)return;
        s.draft=n;if(s.detail==Brightness)restore();dirty();
    }
}
void dragList(int x,int y){
    // Lock one direction after a small jitter threshold. Use incremental deltas
    // once dragging so reversing at the first or last row responds immediately.
    int delta=touch.lastY-y;
    if(touch.axis==Axis::Pending){
        const int dx=abs(x-touch.x),dy=abs(y-touch.y);
        if(std::max(dx,dy)<6)return;
        touch.axis=dy>dx?Axis::Vertical:Axis::Horizontal;
        delta=touch.y-y;
    }
    if(touch.axis==Axis::Vertical){
        auto& list=s.list;
        list.moveTo(list.offset+delta);
        const int top=list.nearest()/list.pitch;
        const int row=std::clamp(touch.firstSelection+int(lroundf(float(touch.y-y)/list.pitch)),top,top+2);
        if(row!=list.selected){list.selected=row;dirty(list.left,list.top,list.width,list.height);}
    }
}
void readClock();
void returnToPage(uint32_t now){
    s.screen=Screen::Active;s.lastInput=now;touch={false,true};
    watchha::page(s.menu?255:s.app);s.wifi=GetHAL().getWifiStatus();
    syncState(true);readClock();restore();dirty();
}
// Invalidate narrow sections along both hand positions instead of a full diagonal rectangle.
// Radius includes the widest hub, antialiasing and shadow of each baked strip.
void dirtyHand(int angle,int tip,int tail){
    const float radians=angle*(3.14159265f/1800.f);
    const float dx=sinf(radians),dy=-cosf(radians);
    int x=233-lroundf(dx*tail),y=233-lroundf(dy*tail);
    for(int r=-tail;r<tip;){
        r=std::min(r+56,tip);
        int u=233+lroundf(dx*r),v=233+lroundf(dy*r);
        dirty(std::min(x,u)-15,std::min(y,v)-15,abs(x-u)+31,abs(y-v)+31);
        x=u;y=v;
    }
}
void showSaver(uint32_t now){
    const bool card=s.wifi.enabled && (!s.wifi.connected || !s.pairedBefore);
    const bool entering=s.screen!=Screen::Saver || card!=s.setupCard;
    s.setupCard=card;
    if(entering){
        // The camera, music and dial share one backdrop buffer. Stop photo delivery first.
        watchha::page(255);s.frozen=s.coverReady=s.cameraReady=false;s.screen=Screen::Saver;
        s.dialStart=now;
    }
    if(card){if(entering)dirty();return;}
    if(!entering && now-s.lastDialRead<LV_DEF_REFR_PERIOD)return;
    s.lastDialRead=now;
    uint16_t fraction;
    const auto t=GetHAL().getTimeHms(&fraction);
    const int ms=((t.hour%12)*3600+t.minute*60+t.second)*1000+fraction;
    // Sample actual time rather than accumulating frame increments. A slow frame cannot add drift.
    Dial next{ms/12000,ms/1000%3600,(ms%60000)*3/50};
    const uint32_t elapsed=now-s.dialStart+500; // start with eyes open
    const int blink=abs(int((elapsed%3500+1750)%3500)-1750);
    const int wink=elapsed%4200;
    next.look=lroundf(5.58f*sinf((elapsed%5236)*.0012f));
    next.left=eyeClosed+std::min(4,(blink*24+500)/1000);
    next.right=(wink>3170&&wink<3750)?int(eyeWink):next.left;
    if(entering)dirty();
    else{
        const auto& prev=s.dial;
        auto changed=[](int a,int b,int tip,int tail){
            if(a!=b){dirtyHand(a,tip,tail);dirtyHand(b,tip,tail);}
        };
        changed(prev.hour,next.hour,118,28);
        changed(prev.minute,next.minute,182,28);
        changed(prev.second,next.second,206,41);
        if(prev.look!=next.look||prev.left!=next.left)dirty(175,274,60,52);
        if(prev.look!=next.look||prev.right!=next.right)dirty(231,274,60,52);
    }
    s.dial=next;
}
const char* sample(uint32_t now){
    auto& hal=GetHAL();auto key=s.keys.update();auto t=pointer;if(hal.getTouchPoint().num>1)t.num=2;
    bool pressed=hal.btnA.isPressed()||hal.btnB.isPressed();
    if(s.guide){
        if(key==input::KeyEvent::GoHome || now-s.guideStarted>=guideDurationMs){
            s.guide=false;
            s.lastInput=now;
            // Swallow any release belonging to the guide, not the first menu item.
            touch={false,pressed || t.num!=0};
            dirty();
        }
        return nullptr;
    }
    if(t.num||pressed||key!=input::KeyEvent::None){
        s.lastInput=now;
        if(s.screen!=Screen::Active)returnToPage(now);
    }
    if(touch.block){
        if(!t.num&&!pressed){
            touch={};
            if(inSettingsList()&&!s.list.snapping)s.list.snapTo(s.list.nearest(),now);
        }
        return nullptr;
    }
    if(s.screen!=Screen::Active)return nullptr;
    if(key!=input::KeyEvent::None){
        const bool chord=key==input::KeyEvent::GoHome;
        if(chord || !touch.down){
            touch={false,pressed||t.num!=0};
            if(chord)back();
            else navigate(key==input::KeyEvent::GoNext?1:-1,now);
        }
        return nullptr;
    }
    if(t.num>1){
        if(inSettingsList())s.list.snapping=false;
        touch={false,true};return nullptr;
    }
    if(t.num){
        if(!touch.down){
            touch={true,false,false,t.x,t.y,t.x,t.y};
            touch.firstSelection=s.list.selected;
            if(!s.menu && s.app==Music && available() && s.playerVolume>=0 && abs(t.y-301)<=27 && abs(t.x-226)<=132)touch.drag=true;
            if(!s.menu && s.app==Light && available() && abs(t.x-325)<=47 && abs(t.y-227)<=128)touch.drag=true;
            if(!s.menu && s.app==Setup && (s.detail==Brightness||s.detail==Volume)){
                float r=hypotf(t.x-233,t.y-233);touch.drag=r>=171 && (t.y<233||abs(t.x-233)>=100);
            }
        }
        if(inSettingsList()){
            s.list.snapping=false; // Grab a moving list at its current pixel, not its destination.
            dragList(t.x,t.y);
        }
        touch.lastX=t.x;touch.lastY=t.y;
        if(touch.drag)adjust(t.x,t.y);
    }else if(touch.down){
        touch.down=false;s.lastInput=now;
        if(touch.drag){
            touch.drag=false;
            if(s.app==Light)command(watchha::Dim,s.light);
            if(s.app==Music)command(watchha::PlayerVolume,s.playerVolume);
            return nullptr;
        }
        int dx=touch.lastX-touch.x,dy=touch.lastY-touch.y;
        if(inSettingsList()&&touch.axis==Axis::Vertical){
            s.list.snapTo(s.list.nearest(),now);
        }else if(abs(dx)>55 && abs(dx)>abs(dy) && s.menu && !s.editing){
            step(dx<0?1:-1);
        }else if(inSettingsList()&&(touch.axis!=Axis::Pending||s.list.offset!=s.list.nearest())){
            // Cancelled horizontal gesture or a tap that stopped an unfinished snap.
            s.list.snapTo(s.list.nearest(),now);
        }else if(abs(dx)<26&&abs(dy)<26){
            bool volumePreview=!s.menu && s.app==Setup && s.detail==Volume && hit(touch.x,touch.y,233,325,44);
            const char* result=tap(touch.x,touch.y,now);
            if(!volumePreview&&!s.link.recording && (s.menu||s.app!=Assist||!s.link.busy)) feedback();
            return result;
        }
    }
    return nullptr;
}
bool init(){

    decoder=static_cast<tinfl_decompressor*>(psram(sizeof(tinfl_decompressor)));if(!decoder)return false;

    scene=static_cast<uint8_t*>(psram(466*466*2));if(!scene)return false;
    const auto &guide=stopwatch_assets::go_home_guide;
    const auto *pixels=static_cast<const uint16_t*>(guide.data);
    for(size_t i=0;i<guide.width*guide.height;i++)reinterpret_cast<uint16_t*>(scene)[i]=__builtin_bswap16(pixels[i]);
    // Decode small UI masks once, keep only one full-screen backdrop in PSRAM.
    for(int id=0;id<Count;id++)if(images[id].w<466 && !load(id))return false;
    lv_obj_add_event_cb(surface,[](lv_event_t* e){Paint{lv_event_get_layer(e)}.render();},LV_EVENT_DRAW_MAIN,nullptr);
    auto& hal=GetHAL();s.level=hal.getBackLightBrightness();s.volume=hal.getSpeakerVolume(true);
    s.timeout=stopwatch::screen_off.load();
    s.saverDelay=stopwatch::screensaver.load();
    s.pairedBefore=Settings("native_ha").GetInt("bound",-1)>=0;
    hal.playBootSfx();return true;
}
void readClock(){auto t=GetHAL().getTimeHms();int n=int(t.hour)*60+t.minute;
    if(n!=s.shownMinute){s.shownMinute=n;if(s.menu&&!s.editing)dirty(169,13,128,49);}}
} // namespace
void attach(lv_obj_t *page){surface=page;}
bool owns_panel(){return active && s.screen!=Screen::Off;}
void sync_menu(lv_obj_t *label, lv_obj_t *dot, lv_obj_t *clock, lv_obj_t *progress){
    static int last=-1,online=-1;
    if(!label || !dot || !clock || !progress)return;
    static int minute=-1;
    const bool show=s.menu && !s.editing && !s.guide && s.screen==Screen::Active;
    if(!show){
        if(last>=0){lv_obj_set_hidden(label,true);lv_obj_set_hidden(dot,true);lv_obj_set_hidden(clock,true);lv_obj_set_hidden(progress,true);last=online=minute=-1;}
        return;
    }
    if(last!=s.app){
        if(last<0){lv_obj_set_style_text_font(label,font(36),0);lv_obj_set_hidden(label,false);lv_obj_set_hidden(dot,false);}
        if(last<0){
            lv_obj_set_style_text_font(clock,font(24),0);
            lv_obj_set_hidden(clock,false);
            lv_obj_set_hidden(progress,false);
        }
        for(int i=0;i<9;++i){
            if(last>=0 && i!=last && i!=s.app)continue;
            auto page=lv_obj_get_child(progress,i);
            if(!page)continue;
            lv_obj_set_width(page,i==s.app?18:6);
            lv_obj_set_style_bg_color(page,lv_color_hex(watch_config::progress_colors[i==s.app]),0);
        }
        lv_label_set_text_static(label,names[s.app]);last=s.app;
    }
    if(minute!=s.shownMinute){
        minute=s.shownMinute;
        const auto value=timeText(minute/60,minute%60);
        lv_label_set_text(clock,value.c_str());
    }
    int state=configured(s.app);
    if(online!=state){lv_obj_set_style_bg_color(dot,lv_color_hex(watch_config::status_colors[state]),0);online=state;}
}
void resume(){
    const bool firstOpen=!initialized;
    if(firstOpen && !init()){
        ESP_LOGE("Dashboard","LVGL or PSRAM allocation failed");
        GetHAL().getDisplay().drawString("UI memory error",145,210);GetHAL().getDisplay().display();

        return;
    }
    initialized=active=true;
    watchha::page(255);touch={false,true};s.screen=Screen::Active;s.menu=true;s.detail=-1;
    s.guide=firstOpen;
    s.lastInput=s.lastTick=s.lastMotion=GetHAL().millis();readClock();restore();dirty();
    if(s.guide)s.guideStarted=GetHAL().millis();
}
void suspend(){active=false;if(s.pairing)endPairing();watchha::page(255);if(initialized){touch={};restore();GetHAL().getDisplay().waitDisplay();}}
const char* update(){
    auto& hal=GetHAL();if(!active)return nullptr;
    uint32_t now=hal.millis();s.lastTick=now;
    if(hal.takeFrameInvalidation())returnToPage(now);
    const int off = stopwatch::screen_off.load(), saver = stopwatch::screensaver.load();
    if (s.timeout != off || s.saverDelay != saver) {
        Settings settings("system", true);
        if (s.timeout != off) settings.SetInt("ui_timeout", off);
        if (s.saverDelay != saver) settings.SetInt("ui_saver", saver);
        s.timeout = off;
        s.saverDelay = saver;
        dirty();
    }
    if(now-s.lastPoll>=(!s.menu&&s.app==Assist&&s.link.busy?80u:300u)){
        s.lastPoll=now;auto w=hal.getWifiStatus();watchha::network(w.connected);
        const bool changed=w!=s.wifi,wasOnline=s.link.online;
        s.wifi=w;
        if(s.pairing)refreshPairing();
        if(s.screen!=Screen::Off)syncState();
        if(s.screen==Screen::Saver && changed)dirty();
        if(s.screen==Screen::Active){
            readClock();
            if(!s.menu && s.app==Setup && (changed||wasOnline!=s.link.online) && (s.detail<0||s.detail==Wifi))dirty();
            if(!s.menu&&s.app==Music&&available()&&watchha::photo(scene,true,s.link.state.artRevision)){cached=-1;s.coverReady=true;dirty();}
            if(!s.cameraReady && s.frozen){s.frozen=false;watchha::pauseCamera(false);}
            if(s.cameraReady&&!s.frozen&&now-s.imageTime>watch_config::camera_stale_timeout){s.cameraReady=false;dirty();}
        }
    }
    auto stock=sample(now);if(stock||s.screen==Screen::Off)return stock;
    // Both deadlines start at the last user input. A saver tick never wakes the panel
    // or extends its lifetime, even if both deadlines occur on the same frame.
    // Never suspend the Assist stream in the middle of a slow recognition run.
    if(!s.menu && s.app==Assist && s.link.busy && s.screen==Screen::Active)s.lastInput=now;
    const uint32_t idle=s.pairing?0:now-s.lastInput;
    if(timeoutMs[s.timeout] && idle>=timeoutMs[s.timeout]){
        s.screen=Screen::Off;s.frozen=s.coverReady=s.cameraReady=false;
        watchha::page(255);hal.setBackLightBrightness(0);return nullptr;
    }
    if(!s.guide && (s.screen==Screen::Saver||idle>=saverMs[s.saverDelay])){
        if(hal.getBackLightBrightness()>0){showSaver(now);}
        return nullptr;
    }
    // New frames are independent of the slow settings/HA poll. Only pull while
    // the live view owns the shared backdrop, after checking sleep deadlines.
    if(!s.menu && s.app==Camera && available() && !s.frozen &&
       (!s.cameraReady || now-s.imageTime>=watch_config::camera_frame_interval) && watchha::photo(scene,false,0)){
        cached=-1;s.cameraReady=true;s.imageTime=now;dirty();
    }
    if(inSettingsList())s.list.animate(now);
    if(!s.menu && s.app==Assist && available()){
        if(now-s.lastMotion>=33){
            s.lastMotion=now;s.phase=now%62832;dirty(170,161,126,82);
            if(s.voice==3){
                replyLine.advance(s.link,now);
                if(s.link.busy)dirty(210,398,46,14);
            }
        }
    }
    if(!s.menu && s.app==Fan && available() && s.fan && now-s.lastMotion>=33){
        constexpr int period[]={4000,2400,1400,800};
        s.phase=(s.phase+std::min<uint32_t>(now-s.lastMotion,100)*3600/period[s.speed])%3600;
        s.lastMotion=now;dirty(0,48,466,240);
    }
    return nullptr;
}
} // namespace dashboard

void stopwatch::touch(int x,int y){dashboard::setPointer(x,y);}
void stopwatch::release(){dashboard::releasePointer();}
