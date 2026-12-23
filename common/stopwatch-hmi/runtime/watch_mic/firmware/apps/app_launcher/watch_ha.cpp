// SPDX-License-Identifier: MIT
#include "ha_sync.h"
#include "esphome/core/defines.h"
#include "esphome/components/time/posix_tz.h"
#include <hal/hal.h>
#include "esphome/components/api/api_server.h"
#include "esphome/components/api/homeassistant_service.h"
#include "esphome/components/voice_assistant/voice_assistant.h"
#include "esphome/components/watch_mic/watch_mic.h"
#include "esphome/components/network/util.h"
#include "esphome/components/text/text.h"
#include <esp_timer.h>
#include <esp_system.h>
#include <esp_rom_sys.h>
#include <freertos/queue.h>
#include <esp_heap_caps.h>
#include <mutex>
#include <algorithm>
#include <iterator>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

namespace watchha {
std::string stationIP();
bool captureMic(std::vector<int16_t>&);
void setImage(const std::string& host,const std::string& path,bool cover,uint32_t artRevision);
bool cameraFailed();
}
namespace esphome::network {
static IPAddresses address{};
static bool up=false;
bool watch_sta_connected(){return up;}
IPAddresses watch_sta_addresses(){return address;}
}
namespace esphome::watch_mic {
// The native API loop must never wait for I2S. One consumer owns conversion
// and DMA writes. A generation protects a new reply from an in-flight write.
void WatchSpeaker::begin(){
    std::lock_guard lock(mutex);
    ++generation;head=used=0;played=0;failed=false;enabled=true;
    state_=speaker::STATE_STOPPED;
}
void WatchSpeaker::start(){
    std::lock_guard lock(mutex);
    if(!enabled || task)return;
    if(!ring)ring=static_cast<uint8_t*>(heap_caps_malloc(capacity,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!ring || xTaskCreate([](void* arg){static_cast<WatchSpeaker*>(arg)->output();},
        "watchTTS",7168,this,5,&task)!=pdPASS){
        enabled=false;failed=true;task=nullptr;
    }
}
// ESPHome also calls stop() after a five-second network gap. Permit a later
// packet to restart playback, but never restart a cancelled user request.
void WatchSpeaker::stop(){
    std::lock_guard lock(mutex);
    ++generation;head=used=0;state_=speaker::STATE_STOPPED;
}
void WatchSpeaker::cancel(){
    std::lock_guard lock(mutex);
    ++generation;enabled=false;head=used=0;state_=speaker::STATE_STOPPED;
}
bool WatchSpeaker::has_buffered_data() const {
    std::lock_guard lock(mutex);return used>=2 || is_running();
}
size_t WatchSpeaker::play(const uint8_t* data,size_t n){
    start(); // Audio can arrive before ESPHome's deferred TTS_START callback.
    std::lock_guard lock(mutex);
    if(!enabled)return n; // Drop late packets after leaving HA Bot.
    const size_t count=std::min(n,capacity-used);
    if(!count)return 0;
    const size_t tail=(head+used)%capacity,first=std::min(count,capacity-tail);
    memcpy(ring+tail,data,first);memcpy(ring,data+first,count-first);
    used+=count;if(used>=2)state_=speaker::STATE_RUNNING;
    xTaskNotifyGive(task);
    return count;
}
void WatchSpeaker::output(){
    int16_t in[320],out[882];
    watchha::VoiceResampler converter;
    uint32_t session=0;
    bool draining=false;
    for(;;){
        size_t bytes=0;
        {
            std::lock_guard lock(mutex);
            if(session!=generation){session=generation;converter={};draining=false;}
            bytes=std::min(used,sizeof(in)) & ~size_t(1);
            if(bytes){
                const size_t first=std::min(bytes,capacity-head);
                memcpy(in,ring+head,first);memcpy(reinterpret_cast<uint8_t*>(in)+first,ring,bytes-first);
                head=(head+bytes)%capacity;used-=bytes;
            }
        }
        if(!bytes){
            if(!draining){ulTaskNotifyTake(pdTRUE,portMAX_DELAY);continue;}
            // A short gap is common between network packets. Only flush once
            // at the tail; unlike audioPlay(), never pad each PCM block.
            if(ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(25)))continue;
            memset(out,0,sizeof(out));
            for(int i=0;i<4;i++){
                std::lock_guard audioLock(watchAudioMutex);
                {std::lock_guard lock(mutex);if(session!=generation)break;}
                if(GetHAL().audioStream(out,882)!=1)break;
            }
            draining=false;
            std::lock_guard lock(mutex);
            if(session==generation && used<2)state_=speaker::STATE_STOPPED;
            continue;
        }
        const size_t frames=converter.convert(in,bytes/2,out);
        int status=0;
        for(int retry=0;retry<100;++retry){
            {
                std::lock_guard audioLock(watchAudioMutex);
                {std::lock_guard lock(mutex);if(session!=generation)break;}
                status=GetHAL().audioStream(out,frames);
            }
            if(status)break;
            vTaskDelay(std::max<TickType_t>(1,pdMS_TO_TICKS(10)));
            std::lock_guard lock(mutex);if(session!=generation)break;
        }
        std::lock_guard lock(mutex);
        if(session!=generation)continue;
        draining=true;
        if(status==1)played+=bytes/2;
        else {failed=true;enabled=false;used=0;state_=speaker::STATE_STOPPED;}
    }
}
static std::atomic<bool> recording{false},captureFailed{false};
static std::atomic<unsigned> peak{0};
// Keep blocking I2S reads on the capture task. ESPHome creates/releases the
// MicrophoneSource conversion buffer on loopTask; publish there too so a
// simultaneous stop cannot invalidate the callback's scratch space.
struct MicPacket {uint32_t generation; int16_t mono[320];};
static QueueHandle_t micFrames=nullptr;
void WatchMic::pump(){
    if(!live || !micFrames)return;
    MicPacket packet;
    for(unsigned i=0;i<6 && xQueueReceive(micFrames,&packet,0)==pdTRUE;++i){
        if(packet.generation!=session.load())continue;
        publish_audio_({reinterpret_cast<uint8_t*>(packet.mono),sizeof(packet.mono)},audio_stream_info_);
    }
}
void WatchMic::start(){
    printf("[HA Bot] mic start; internal free=%u\n",unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    if(!micFrames)micFrames=xQueueCreate(6,sizeof(MicPacket));
    if(!micFrames){captureFailed=true;return;}
    xQueueReset(micFrames);
    ++session;
    peak=0;live=true;captureFailed=false;
    if(!task.exchange(true) && xTaskCreate([](void *p){
        static_cast<WatchMic*>(p)->capture();vTaskDelete(nullptr);
    },"watchMic",6144,this,4,nullptr)!=pdPASS){task=false;live=false;captureFailed=true;return;}
    state_=microphone::STATE_RUNNING;
}
void WatchMic::stop(){
    if(live.exchange(false))printf("[HA Bot] mic stop\n");
    state_=microphone::STATE_STOPPED;
}
void WatchMic::capture(){
    std::vector<int16_t> samples; MicPacket packet;
    do {
        unsigned missed=0;
        watchha::MicFrame filter;
        auto current=session.load();
        while(live){
            if(current!=session.load()){current=session.load();filter={};missed=0;}
            if(!watchha::captureMic(samples)){
                if(++missed>=20)captureFailed=true;
                vTaskDelay(pdMS_TO_TICKS(20));continue;
            }
            if(!live)break;
            if(current!=session.load())continue;
            if(!recording.exchange(true))printf("[HA Bot] first mic PCM\n");
            missed=0;
            packet.generation=current;
            const unsigned level=filter.convert(samples.data(),packet.mono);
            if(level>peak.load())peak=level;
            // Keep the API task schedulable even when draining a backlog of RX frames.
            xQueueSend(micFrames,&packet,0); // bounded, never wait for the API
            vTaskDelay(1);
        }
        recording=false;task=false;
    }while(live && !task.exchange(true));
}
}
namespace watchha {
using namespace esphome;
namespace {
constexpr uint8_t bits[]={8,64,16,2,32};
constexpr const char* domains[]={"light.","fan.","climate.","media_player.","camera."};
constexpr const char* modes[]={"cool","heat","dry","auto"};
constexpr const char* winds[]={"auto","low","medium","high"};
struct Slot {Text* field{};char id[101]{};bool present=false;};
constexpr int slotCount=std::size(domains);
static_assert(std::size(bits)==slotCount);
Slot slots[slotCount];
std::mutex guard;
View view;
int active=255;
bool cameraPaused=false;
bool initialized=false,details=false,linked=false,expired=false;
uint32_t failedAt=0,speechAt=0,lastCall=0,busyAt=0;
std::string picture,cover,playerPicture,localPlayerPicture;
FanPending fanPending;
LevelPending tempPending,modePending;
MusicPending musicPending;
bool sttReady=false;
AssistCompletion assistResult;
std::string trackTitle,mediaUrl,mediaType;
Text *speakerField=nullptr;
char speakerId[101]{};
OutputRoute proxyRoute;
void clearProxy(){proxyRoute={};watch_mic::WatchMusic::instance->expectProxy(false);}
void updateCover(){
    const auto& src=localPlayerPicture.empty()?playerPicture:localPlayerPicture;
    if(cover!=src){cover=src;++view.state.artRevision;}
}
struct Request {Op op=None;int value=0,mode=0;uint32_t generation=0;};
Request pending;
LightPending lightPending;
uint32_t now(){return esp_timer_get_time()/1000;}
AssistHeartbeat assistLoop;
void superviseAssist(void*){
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(500));
        const auto sampled=assistLoop.last.load();
        if(assistLoop.stalled(sampled,now())){
            esp_rom_printf("[HA Bot] no API poll for 20s during voice, restarting\n");
            esp_restart();
        }
    }
}
void fail(){view.failed=true;failedAt=now();lightPending={};musicPending.clear();fanPending={};tempPending=modePending={};view.busy=false;}
void voiceFailure(const std::string& reason){
    watch_mic::WatchSpeaker::instance->cancel();
    view.starting=view.recording=false;view.state.reply.clear();
    std::snprintf(view.state.voiceError,sizeof(view.state.voiceError),"%s",reason.c_str());
    speechAt=0;fail();
}

// ESPHome 2026.12.2 calls on_time_sync BEFORE applying the timezone in the
// same API packet. Both this poll and that callback run on the ESPHome task.
bool rtcSyncPending=false;
void pollClock(){
    static bool synced=false;
    static uint32_t checkedAt=0;
    static int32_t lastOffset=INT32_MAX;
    const uint32_t ms=now();
    if(!rtcSyncPending && (!synced || ms-checkedAt<1000))return;
    checkedAt=ms;
    const auto epoch=std::time(nullptr);
    if(epoch<esphome::internal::MIN_VALID_EPOCH || epoch>=4102444800LL){rtcSyncPending=false;return;}
    const auto& zone=esphome::time::get_global_tz();
    const int32_t offset=esphome::time::is_in_dst(epoch,zone) ? zone.dst_offset_seconds : zone.std_offset_seconds;
    if(offset!=lastOffset){
        const auto tz=libcTimezone(offset);
        if(!tz.empty() && GetHAL().getTimezone()!=tz)GetHAL().setTimezone(tz);
        lastOffset=offset;
    }
    if(rtcSyncPending){
        // The RX8130 stores UTC; only the display and alarm use local time.
        GetHAL().syncSystemTimeToRtc();
        synced=true;
        rtcSyncPending=false;
    }
}
template<size_t N> void label(char (&dest)[N],const std::string& value){
    size_t i=0;
    for(unsigned char c:value){if(i==N-1)break;if(c>=32 && c<127)dest[i++]=c;}
    dest[i]=0;
}
bool valid(int i,const std::string& s){
    size_t n=strlen(domains[i]);
    return s.size()>n && s.size()<=100 && s.starts_with(domains[i]) &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_",n)==std::string::npos;
}
void state(int index,const char* attr,StringRef input){
    std::lock_guard lock(guard);
    auto& slot=slots[index];if(!slot.id[0])return;
    std::string v=input.str();
    if(!hasState(v))v.clear();
    auto &s=view.state;
    if(!attr){
        slot.present=!v.empty();
        switch(index){
        case 0:
            s.lit=v=="on";
            if(slot.present)lightPending.report(s,false,now());
            else {lightPending={};s.brightness=0;}
            break;
        case 1:
            s.fan=v=="on";
            if(slot.present)fanPending.report(s,now());
            else {fanPending={};s.speed=0;}
            break;
        case 2:
            s.ac=slot.present&&v!="off";
            if(!slot.present)tempPending=modePending={};
            for(int i=0;i<4;i++)if(v==modes[i]){s.mode=i;modePending.report(i,now());}
            break;
        case 3:
            if(v!="playing" && v!="paused" && v!="buffering"){mediaUrl.clear();clearProxy();}
            s.playing=v=="playing";musicPending.reportPlaying(s.playing,now());
            if(!slot.present){trackTitle.clear();s.volume=-1;musicPending.clear();playerPicture.clear();localPlayerPicture.clear();updateCover();s.title[0]=s.artist[0]=0;}
            break;
        }
        return;
    }
    int n=std::clamp(atoi(v.c_str()),0,255);
    if(!strcmp(attr,"brightness")){
        s.brightness=static_cast<uint8_t>((n*100+127)/255);
        lightPending.report(s,true,now());
    }
    else if(!strcmp(attr,"percentage")){
        s.speed=std::min(4,(n+24)/25);fanPending.report(s,now());
    }else if(!strcmp(attr,"temperature")){
        s.temp=n?std::clamp(n,16,30):0;tempPending.report(s.temp,now());
    }
    else if(!strcmp(attr,"fan_mode")){for(int j=0;j<4;j++)if(v==winds[j])s.wind=j;}
    else if(!strcmp(attr,"swing_mode"))s.swing=!v.empty()&&v!="off";
    else if(!strcmp(attr,"media_title")){
        // Some players reuse the same proxy URL between tracks.
        if(trackTitle!=v){trackTitle=v;label(s.title,v);++s.artRevision;}
    }
    else if(!strcmp(attr,"media_content_id")){
        if(mediaUrl!=v)clearProxy();
        mediaUrl=v;
    }
    else if(!strcmp(attr,"media_content_type"))mediaType=v;
    else if(!strcmp(attr,"media_artist"))label(s.artist,v);
    else if(!strcmp(attr,"volume_level")){
        s.volume=volumePercent(v);musicPending.reportVolume(s.volume,now());
    }else if(!strcmp(attr,"entity_picture") || !strcmp(attr,"entity_picture_local")){
        if(!localPicture(v,slot.id,index==3))v.clear();
        if(index==3){
            if(!strcmp(attr,"entity_picture_local"))localPlayerPicture=v;
            else playerPicture=v;
            updateCover();
        }else picture=v;
    }
}
void subscribe(){
    // A pointer to one immutable route fits ESPHome's inline callback storage.
    struct Route {uint8_t i;const char *attr;};
    static constexpr Route routes[]={
        {0,nullptr},{1,nullptr},{2,nullptr},{3,nullptr},{4,nullptr},
        {0,"brightness"},{1,"percentage"},{2,"temperature"},{2,"fan_mode"},{2,"swing_mode"},
        {3,"media_content_id"},{3,"media_content_type"},{3,"media_title"},{3,"media_artist"},{3,"volume_level"},{3,"entity_picture"},{3,"entity_picture_local"},{4,"entity_picture"}
    };
    for(const auto& route:routes){
        const auto *r=&route;
        api::global_api_server->subscribe_home_assistant_state(slots[r->i].id,r->attr,[r](StringRef v){state(r->i,r->attr,v);});
    }
}
void refresh(int index,bool initial){
    auto &slot=slots[index];auto &raw=slot.field->state;
    const char* next=valid(index,raw)?raw.c_str():"";
    if(index==3 && speakerId[0] && isSelfMediaBinding(next,speakerId))next="";
    if(!strcmp(slot.id,next))return;
    strcpy(slot.id,next);slot.present=false;
    auto& s=view.state;++s.binding;
    if(index==0){lightPending={};s.lit=s.brightness=0;}
    if(index==1){fanPending={};s.speed=s.fan=0;}
    if(index==2){tempPending=modePending={};s.temp=s.ac=s.mode=0;}
    if(index==3){mediaUrl.clear();mediaType.clear();clearProxy();watch_mic::WatchMusic::instance->resetSource();trackTitle.clear();s.title[0]=s.artist[0]=0;s.playing=false;s.volume=-1;musicPending.clear();playerPicture.clear();localPlayerPicture.clear();updateCover();}
    if(index==4)picture.clear();
    auto *server=api::global_api_server;
    server->update_state_subscription_entity_id(slot.id);
    if(!initial && slot.id[0])for(auto& client:server->active_clients())client->resend_state_subscriptions(slot.id);
}
void routeMediaToWatchSpeaker(api::APIServer *server,bool online,bool playing){
    auto *music=watch_mic::WatchMusic::instance;
    if(!online || !slots[3].present || !playing || speechAt || music->direct())return;
    if(music->streaming() || !proxyRoute.ready(now()) || !mediaUrl.starts_with("media-source://"))return;
    const auto action=speakerMediaAction(speakerId,mediaUrl,mediaType);
    if(!action.ready)return;
    api::HomeassistantActionRequest call;
    const char *service="media_player.play_media";
    call.service={service,strlen(service)};call.data.init(3);
    auto field=[&](const char *key,const char *value){
        api::HomeassistantServiceMap pair;pair.key={key,strlen(key)};pair.value={value,strlen(value)};call.data.push_back(pair);
    };
    field("entity_id",action.entity.c_str());field("media_content_id",action.mediaId.c_str());
    field("media_content_type",action.mediaType.c_str());
    music->expectProxy(true);
    const auto id=call.call_id=server->next_action_response_call_id();proxyRoute.begin(id,now());
    printf("[WatchMusic] request %s\n",service);
    const bool sent=server->send_homeassistant_action(call);
    server->register_action_response_callback(id,sent,[id](const api::ActionResponse &result){
        std::lock_guard lock(guard);
        if(!proxyRoute.finish(id,result.is_success()))return;
        if(!result.is_success())watch_mic::WatchMusic::instance->expectProxy(false);
        printf("[WatchMusic] play_media %s\n",result.is_success()?"accepted":"failed");
    });
}

void execute(Request q){
    auto *server=api::global_api_server;
    if(!view.online||q.generation!=view.state.binding){fail();return;}
    auto* music=watch_mic::WatchMusic::instance;
    const auto action=musicAction(q.op,q.value,music->direct() || !slots[3].id[0]);
    const char *service=nullptr,*key=nullptr;std::string val;int i=0,v=q.value,m=std::clamp(q.mode,0,3);
    if(action.handled){
        // A bound source owns transport. Do not send a second play/pause to its Sendspin group.
        const bool applied=!action.applyLocal || (music->streaming() && !action.localOnly && q.op==Play) || music->request(q.op,q.value);
        if(action.localOnly){
            if(!applied){fail();return;}
            view.state.ack++;view.busy=false;return;
        }
        // A missing local stream must never block controls for the bound player.
        i=3;service=action.service;key=action.key;val=action.value;
    }else switch(q.op){
    case LightPower:service=v?"light.turn_on":"light.turn_off";break;
    case Dim:service="light.turn_on";key="brightness_pct";val=std::to_string(v);break;
    case FanPower:i=1;service=v?"fan.turn_on":"fan.turn_off";break;
    case Speed:
        // Off -> requested level in one HA action; never race two separate RPCs.
        i=1;service=fanPending.speedService(view.state.fan);key="percentage";val=std::to_string(v);break;
    case AcPower:case AcMode:i=2;service="climate.set_hvac_mode";key="hvac_mode";val=q.op==AcPower&&!v?"off":modes[m];break;
    case Target:i=2;service="climate.set_temperature";key="temperature";val=std::to_string(std::clamp(v,16,30));break;
    case Wind:i=2;service="climate.set_fan_mode";key="fan_mode";val=winds[std::clamp(v,0,3)];break;
    case Swing:i=2;service="climate.set_swing_mode";key="swing_mode";val=v?"on":"off";break;
    case Speak:{auto *va=voice_assistant::global_voice_assistant;
        if(active!=0){view.busy=false;return;}
        if(!va->get_api_connection()){voiceFailure("Assist disconnected");return;}
        if(va->is_running()){voiceFailure("Assist busy - retry");return;}
        speechAt=now();assistResult={};sttReady=false;view.starting=true;view.state.voiceCode[0]=0;
        view.state.reply.clear();view.state.voiceError[0]=0;
        printf("[HA Bot] starting; sendspin=%d\n",int(music->streaming()));
        music->interrupt();
        watch_mic::WatchSpeaker::instance->begin();
        watch_mic::captureFailed=false;
        va->request_start(false,true);return;}
    default:fail();return;
    }
    if(!slots[i].present||!slots[i].id[0]){fail();return;}
    api::HomeassistantActionRequest call;
    call.service={service,strlen(service)};call.data.init(key?2:1);
    auto field=[&](const char *k,const char* value){
        api::HomeassistantServiceMap pair;pair.key={k,strlen(k)};pair.value={value,strlen(value)};call.data.push_back(pair);
    };
    field("entity_id",slots[i].id);
    if(key)field(key,val.c_str());
    const auto id=call.call_id=server->next_action_response_call_id();lastCall=id;
    const bool sent=server->send_homeassistant_action(call);
    server->register_action_response_callback(id,sent,[id](const api::ActionResponse& result){
        std::lock_guard lock(guard);if(id!=lastCall)return;
        view.state.ack++;
        if(!result.is_success()){fail();return;}
        // LightPending keeps the target visible independently of the RPC.
        view.busy=false;
    });
}
}
void bind(Text* l,Text* f,Text* a,Text* m,Text* c,Text* speaker){
    Text* input[]={l,f,a,m,c};
    static_assert(std::size(input)==slotCount);
    std::lock_guard lock(guard);speakerField=speaker;
    view.state.binding=1;
    for(int i=0;i<slotCount;i++)slots[i].field=input[i];
    subscribe();
    for(int i=0;i<slotCount;i++)refresh(i,true);
    if(xTaskCreate(superviseAssist,"assistGuard",3072,nullptr,2,nullptr)!=pdPASS)
        printf("[HA Bot] recovery task unavailable\n");
    initialized=true;
}
void scheduleRtcSync(){rtcSyncPending=true;}
static AssistExit assistExit;
void poll(){
    if(!initialized)return;
    watch_mic::WatchMic::instance->pump();
    pollClock();
    auto ip=stationIP();network::up=!ip.empty();network::address[0]=network::IPAddress(ip.c_str());
    auto* server=api::global_api_server;auto* va=voice_assistant::global_voice_assistant;
    std::lock_guard lock(guard);
    linked=server->get_noise_ctx().has_psk();expired=provisioning::global_provisioning_manager->closed();
    bool online=network::up&&linked&&server->is_connected_with_state_subscription();
    if(!online){
        for(auto &slot:slots)slot.present=false;
        picture.clear();playerPicture.clear();localPlayerPicture.clear();updateCover();pending={};lightPending={};musicPending.clear();fanPending={};tempPending=modePending={};lastCall=0;view.busy=false;
        mediaUrl.clear();mediaType.clear();clearProxy();trackTitle.clear();view.state.volume=-1;view.state.title[0]=view.state.artist[0]=0;
    }
    view.online=online;
    auto& s=view.state;s.bound=s.available=0;
    for(int i=0;i<slotCount;i++){
        refresh(i,false);if(slots[i].id[0])s.bound|=bits[i];if(slots[i].present)s.available|=bits[i];
    }
    const std::string configuredSpeaker=speakerField? speakerField->state : std::string{};
    const std::string nextSpeaker=valid(3,configuredSpeaker)?configuredSpeaker:std::string{};
    if(nextSpeaker!=speakerId){strncpy(speakerId,nextSpeaker.c_str(),sizeof(speakerId)-1);speakerId[sizeof(speakerId)-1]=0;clearProxy();}
    musicPending.setLocal(watch_mic::WatchMusic::instance->direct() || !slots[3].id[0]);
    // Keep native playback status in read(), separate from the linked player state.
    if(online&&(!slots[3].id[0] || watch_mic::WatchMusic::instance->direct()))s.available|=2;
    if(online && va->get_api_connection())s.available|=1,s.bound|=1;
    if(view.failed && now()-failedAt>(active==0?8000u:3000u))view.failed=false;
    if(assistExit.take()) va->watch_force_end();
    const bool closing=assistExit.hold(va->is_running());
    if(pending.op!=None && !(closing && pending.op==Speak)){
        auto q=pending;pending={};execute(q);
    }
    routeMediaToWatchSpeaker(server,online,s.playing && musicPending.playing(s.playing));
    if(proxyRoute.attempts && now()-proxyRoute.since>10000)watch_mic::WatchMusic::instance->expectProxy(false);
    lightPending.expire(now());
    musicPending.expire(now());fanPending.expire(now());tempPending.expire(now());modePending.expire(now());
    if(speechAt){
        const auto ms=now();
        auto *speaker=watch_mic::WatchSpeaker::instance;
        const uint32_t played=speaker->played.load();
        if(view.spoken!=played){view.spoken=played;speechAt=ms;}
        if(auto total=va->reply_frames())view.totalSpeech=total;
        if(speaker->failed)view.audioFailed=true;
        if(active!=0){speaker->cancel();va->watch_force_end();speechAt=0;view.busy=false;s.reply.clear();}
        else if(!online || !va->get_api_connection()){va->request_stop();voiceFailure("Assist disconnected");}
        else if(watch_mic::captureFailed){va->request_stop();voiceFailure("Microphone unavailable");}
        else if(assistTimedOut(sttReady,ms,speechAt)){
            printf("[HA Bot] timeout; listening=%d mic=%d frames=%lu\n",int(sttReady),int(watch_mic::recording.load()),(unsigned long)played);
            va->request_stop();
            if(s.reply.empty())voiceFailure(sttReady?"Assist timed out":"Start timed out - retry");
            else {speaker->cancel();view.audioFailed=true;speechAt=0;view.busy=false;}
        }
        else {
            const auto result=assistResult.check(va->is_running() || speaker->has_buffered_data(),!s.reply.empty(),ms);
            if(result!=AssistCompletion::Waiting){
                printf("[HA Bot] session done; frames=%lu\n",(unsigned long)played);
                speechAt=0;view.busy=false;
                speaker->cancel();
                if(result==AssistCompletion::Done)s.reply="Done";
                else if(result==AssistCompletion::NoResponse)voiceFailure("No response from HA");
            }
        }
    }else if(view.busy && now()-busyAt>6000)fail();
    view.starting=(pending.op==Speak) || (speechAt && !sttReady);
    view.recording=speechAt && sttReady && watch_mic::recording;
    const unsigned peak=watch_mic::peak.exchange(0);
    view.micLevel=view.recording?std::min(100u,peak/48):0;
    watch_mic::WatchMusic::instance->update(online,speechAt!=0,active==1,
        slots[3].id[0],slots[3].present,musicPending.playing(s.playing),mediaUrl);
    if(musicPending.local){auto actual=s;watch_mic::WatchMusic::instance->display(actual);musicPending.confirmLocal(actual,now());}
    std::string host;
    const bool music=!watch_mic::WatchMusic::instance->direct() && active==1 && (s.available&2) && !cover.empty();
    if(online && (music || (active==5 && !cameraPaused && (s.available&32)))){
        for(auto& client:server->active_clients())if(client->is_authenticated()&&strstr(client->get_name(),"Home Assistant")){
            char buf[esphome::socket::SOCKADDR_STR_LEN];host=client->get_peername_to(buf);break;
        }
        if(!music)view.failed=picture.empty()||host.empty()||cameraFailed();
    }
    setImage(host,host.empty()?"":(music?cover:picture),music,music?s.artRevision:0);
    assistLoop.update(speechAt!=0 || pending.op==Speak,now());
}
void reply(const std::string& v){
    std::lock_guard lock(guard);if(!speechAt)return;
    speechAt=now();view.state.reply=v;
    for(auto& c:view.state.reply)if(static_cast<unsigned char>(c)<32)c=' ';
}
void listening(){
    std::lock_guard lock(guard);if(!speechAt)return;
    if(sttReady){ // Assist can request a follow-up turn without a new tap.
        watch_mic::WatchSpeaker::instance->begin();
        view.spoken=view.totalSpeech=0;view.audioFailed=false;view.state.reply.clear();assistResult={};
    }
    printf("[HA Bot] listening\n");
    speechAt=now();sttReady=true;
}
void intentDone(){std::lock_guard lock(guard);if(speechAt)assistResult.intent=true;}
void speechEnd(){std::lock_guard lock(guard);if(speechAt)assistResult.ended=true;}
void error(const std::string& code){
    std::lock_guard lock(guard);
    if(!speechAt)return;
    std::printf("[HA Bot] Assist error: %.64s\n",code.c_str());
    if((assistResult.intent || !view.state.reply.empty()) && code.starts_with("tts-")){
        view.audioFailed=true;
        if(view.state.reply.empty())view.state.reply="TTS unavailable";
        assistResult.ended=true;return;
    }
    label(view.state.voiceCode,code);
    voiceFailure(voiceProblem(code));
}
void network(bool connected){if(!connected)closePairing();}
bool beginPairing(){std::lock_guard lock(guard);details=true;return true;}
void closePairing(){std::lock_guard lock(guard);details=false;}
PairInfo pairingInfo(){std::lock_guard lock(guard);return {!details?PairStage::Closed:view.online?PairStage::Online:linked?PairStage::Linked:expired?PairStage::Expired:PairStage::Waiting};}
void pauseCamera(bool paused){
    std::lock_guard lock(guard);
    cameraPaused=paused && active==5;
    if(cameraPaused)setImage("","",false,0);
}
void page(int p){
    std::lock_guard lock(guard);
    if(active==0 && p!=0 && (speechAt || pending.op==Speak)){
        if(pending.op==Speak)pending={};
        if(speechAt)assistExit.post();
        watch_mic::WatchSpeaker::instance->cancel();
        speechAt=0;sttReady=false;assistResult={};
        view.starting=view.recording=view.busy=false;
        view.spoken=view.totalSpeech=view.micLevel=0;
        view.audioFailed=false;view.state.reply.clear();view.state.voiceCode[0]=0;
    }
    if(active!=p){
        view.failed=false;cameraPaused=false;
        if(active==5 || active==1)setImage("","",false,0);
    }
    active=p;
}
View read(){
    std::lock_guard lock(guard);
    auto copy=lightPending.visible(view);
    watch_mic::WatchMusic::instance->display(copy.state);
    musicPending.display(copy.state);
    fanPending.display(copy.state);
    if(modePending.target>=0){copy.state.mode=modePending.target;copy.state.ac=true;}
    if(tempPending.target>=0)copy.state.temp=tempPending.target;
    return copy;
}
bool send(Op op,int value,int mode){
    std::lock_guard lock(guard);if(!view.online || active>6 || !(view.state.available&(1<<active)) || speechAt)return false;
    lastCall=0; // Ignore replies from the prior command even before poll() sends this one.
    pending={op,value,mode,view.state.binding};
    if(op==Speed)fanPending.startSpeed(value,view.state.fan,now());
    if(op==FanPower)fanPending.startPower(value!=0,now());
    if(op==AcMode){modePending={mode,now(),false};tempPending={};}
    if(op==AcPower)modePending=tempPending={};
    if(op==Target)tempPending={value,now(),false};
    if(op==Speak){
        assistLoop.update(true,now());
        view.starting=true;view.state.voiceCode[0]=0;view.state.reply.clear();
        view.spoken=view.totalSpeech=0;view.audioFailed=false;
    }
    musicPending.setLocal(watch_mic::WatchMusic::instance->direct() || !slots[3].id[0]);
    musicPending.start(op,value,now());
    if(op==Dim)lightPending.start(true,std::clamp(value,1,100),now());
    else if(op==LightPower)lightPending.start(value!=0,0,now());
    view.busy=true;view.failed=false;busyAt=now();return true;
}
}
