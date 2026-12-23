// SPDX-License-Identifier: MIT
#ifdef WATCH_MUSIC_HOST
#include "music_host.h"
#else
#include "watch_mic.h"
#include <hal/hal.h>
#include <esp_http_client.h>
#include <esp_timer.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
#endif
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "apps/app_launcher/music_audio.h"
#include <cmath>
#include <memory>

namespace esphome::watch_mic {
namespace {
using namespace media_player;
using media_source::MediaSourceCommand;
using media_source::MediaSourceState;
struct Engine : media_source::MediaSourceListener {
    media_source::MediaSource *stream=nullptr;
    bool live=false,proxyPending=false,proxy=false;
    // Sendspin decodes FLAC/PCM on its own task. Only that task touches this scratch buffer.
    std::array<int16_t,441> mono{};
    int64_t finishUs=0;
    // Owned exclusively by the Sendspin sync thread.
    unsigned fadeFrames=0;
    int64_t lastGapLog=0;
    static constexpr unsigned fadeLength=220; // ~5 ms at 44.1 kHz
    static int16_t protectPeak(int sample){
        // A soft knee on only the highest peaks, without boosting quiet passages or noise.
        const int over=std::abs(sample)-24576;
        if(over<=0)return int16_t(sample);
        const int peak=24576+over*8192/(8192+over);
        return int16_t(sample<0?-peak:peak);
    }
    bool signal=false;
    uint32_t silentFrames=0;
    void request_play_uri(const std::string &uri) override {
        if(!stream->play_uri(uri))printf("[WatchMusic] Sendspin start rejected\n");
    }
    void report_state(MediaSourceState state) override {
        std::lock_guard lock(mutex);
        live=state==MediaSourceState::PLAYING;
        if(live){
            stop("Sendspin buffering");direct=proxy=proxyPending=false;
            finishUs=0;signal=false;silentFrames=0;
            printf("[WatchMusic] Sendspin stream started\n");
        }else if(url.empty()){
            printf("[WatchMusic] Sendspin ended; PCM=%d, signal=%d\n",int(hadAudio),int(signal));
            message("Sendspin idle");hadAudio=false;
        }
    }
    void request_volume(float level) override {
        std::lock_guard lock(mutex);
        volume=std::clamp(int(std::lround(level*100)),0,100);
        if(GetHAL().getSpeakerVolume()!=volume)GetHAL().setSpeakerVolume(volume,false);
    }
    void request_mute(bool value) override {std::lock_guard lock(mutex);muted=value;}
    size_t write_audio(const uint8_t *data,size_t length,uint32_t,const audio::AudioStreamInfo &info) override {
        const size_t channels=info.get_channels();
        if(info.get_sample_rate()!=44100 || info.get_bits_per_sample()!=16 || (channels!=1 && channels!=2))return 0;
        const size_t stride=2*channels,frames=std::min(mono.size(),length/stride);
        if(!frames)return 0;
        bool discard;
        int64_t finish;
        const auto durationUs=int64_t((frames*1000000ULL+22050)/44100);
        {
            // While Assist owns TX, discard on the group clock without waiting for TTS DMA.
            std::unique_lock outputLock(watchAudioMutex,std::defer_lock);
            std::unique_lock lock(mutex);
            if(!live)return 0;
            if(!suspended && !muted && online && volume>0){
                lock.unlock();
                outputLock.lock();
                lock.lock();
                if(!live)return 0;
            }
            discard=!outputLock.owns_lock() || suspended || muted || !online || volume==0;
            const auto session=epoch;
            const auto started=esp_timer_get_time();
            if(discard){
                fadeFrames=fadeLength;
            }else{
                const auto gap=started-finishUs;
                const bool underrun=finishUs && gap>12000;
                if(underrun)fadeFrames=fadeLength;
                lock.unlock();
                if(underrun && started-lastGapLog>2000000){
                    lastGapLog=started;
                    printf("[WatchMusic] PCM late by %ld ms\n",long(gap/1000));
                }
                int peak=0;
                for(size_t i=0;i<frames;i++){
                    const auto *p=data+i*stride;
                    int l=int16_t(watchaudio::le16(p));
                    mono[i]=protectPeak(channels==1?l:(l+int16_t(watchaudio::le16(p+2)))/2);
                    if(fadeFrames){
                        --fadeFrames;
                        mono[i]=int(mono[i])*int(fadeLength-fadeFrames)/int(fadeLength);
                    }
                    peak=std::max(peak,std::abs(int(mono[i])));
                }
                const int result=GetHAL().audioStream(mono.data(),frames);
                lock.lock();
                if(!live || epoch!=session)return 0;
                if(result<0)message("Speaker unavailable");
                if(result!=1)return 0;
                if(!hadAudio)printf("[WatchMusic] Sendspin PCM -> HAL 44100 Hz, channels=%u, volume=%d\n",unsigned(channels),volume);
                hadAudio=true;
                // Sendspin primes with zero samples. A successful first write is not proof of music.
                if(peak>0){
                    if(!signal || silentFrames>=88200)printf("[WatchMusic] audio signal peak=%d, volume=%d\n",peak,volume);
                    signal=true;silentFrames=0;
                }else if(silentFrames<88200){
                    silentFrames+=frames;
                    if(silentFrames>=88200)printf("[WatchMusic] Sendspin silent PCM for 2s\n");
                }
                message(!volume?"Volume is zero":silentFrames>=88200?"Sendspin - Silent PCM":
                        signal?"Sendspin - Watch speaker":"Sendspin buffering");
            }
            // Estimate the end of a write, not its start. Bound the lead to the IDF
            // TX ring (6 x 240 frames); blocking DMA writes provide the long-term clock.
            constexpr int64_t dmaUs=6LL*240*1000000/44100;
            const auto now=esp_timer_get_time();
            finishUs=finish=std::clamp(std::max(finishUs,started)+durationUs,now,now+dmaUs);
        }
        // Follow the live group clock without queuing stale music or holding either lock during Assist.
        if(discard){
            const auto waitMs=(finish-esp_timer_get_time())/1000;
            if(waitMs>0)vTaskDelay(pdMS_TO_TICKS(int(waitMs)));
        }
        stream->notify_audio_played(frames,finish);
        return frames*stride;
    }
    std::mutex mutex;
    TaskHandle_t fetchTask=nullptr,decodeTask=nullptr;
    static constexpr size_t capacity=128*1024;
    uint8_t *ring=nullptr;
    size_t head=0,used=0;
    uint32_t epoch=0;
    bool initialized=false,ready=false,eof=false,networkError=false;
    bool direct=false,pause=false,suspended=false,muted=false,hadAudio=false,finished=false;
    bool online=false,opened=false;
    int volume=80;
    std::string url,mirrorUrl;
    char status[48]="Send music from HA";

    void message(const char *s){snprintf(status,sizeof(status),"%s",s);}
    bool setup(){
        if(initialized)return ready;
        initialized=true;volume=GetHAL().getSpeakerVolume();
        ring=static_cast<uint8_t*>(heap_caps_malloc(capacity,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        if(!ring){message("Music buffer unavailable");return false;}
        // Decoder scratch lives on a dedicated PSRAM stack, not the API stack.
        if(xTaskCreateWithCaps([](void*){engine().decodeLoop();},"watchMusic",65536,nullptr,4,&decodeTask,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS ||
           xTaskCreateWithCaps([](void*){engine().fetchLoop();},"watchMusicHTTP",16384,nullptr,3,&fetchTask,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS){
            message("Music task unavailable");return false;
        }
        ready=true;return true;
    }
    static Engine& engine();
    bool valid(uint32_t n){std::lock_guard lock(mutex);return n==epoch&&!url.empty();}
    void stop(const char *reason){++epoch;url.clear();used=0;pause=false;hadAudio=false;finished=false;message(reason);}
    bool start(const std::string &source,bool local){
        if(!watchaudio::playableUrl(source)){message("Need playable audio URL");return false;}
        if(!setup())return false;
        printf("[WatchMusic] HTTP audio start (%s)\n",local?"native":"mirror");
        ++epoch;url=source;direct=local;head=used=0;eof=networkError=false;
        pause=false;hadAudio=finished=false;message("Buffering...");
        xTaskNotifyGive(fetchTask);xTaskNotifyGive(decodeTask);return true;
    }
    void fetchLoop(){
        std::array<uint8_t,4096> block{};
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            uint32_t token;std::string source;
            {std::lock_guard lock(mutex);token=epoch;source=url;}
            if(source.empty())continue;
            esp_http_client_config_t cfg{};cfg.url=source.c_str();cfg.timeout_ms=4000;cfg.buffer_size=4096;
            cfg.crt_bundle_attach=esp_crt_bundle_attach;cfg.user_agent="M5Stack-StopWatch/1.0";
            cfg.disable_auto_redirect=true;
            auto client=esp_http_client_init(&cfg);
            bool ok=client!=nullptr;
            if(client){
                esp_http_client_set_header(client,"Accept","audio/mpeg, audio/wav, */*");
                esp_http_client_set_header(client,"Accept-Encoding","identity");
                for(int redirects=0;redirects<6 && valid(token);++redirects){
                    ok=esp_http_client_open(client,0)==ESP_OK;
                    if(!ok)break;
                    if(esp_http_client_fetch_headers(client)<0){ok=false;break;}
                    const int code=esp_http_client_get_status_code(client);
                    printf("[WatchMusic] HTTP status=%d\n",code);
                    if(code==301||code==302||code==303||code==307||code==308){
                        ok=false;
                        if(esp_http_client_set_redirection(client)!=ESP_OK)break;
                        esp_http_client_close(client);continue;
                    }
                    ok=code>=200&&code<300;break;
                }
            }
            while(ok && valid(token)){
                size_t free;
                {std::lock_guard lock(mutex);free=capacity-used;}
                if(free<block.size()){vTaskDelay(pdMS_TO_TICKS(10));continue;}
                int n=esp_http_client_read(client,reinterpret_cast<char*>(block.data()),block.size());
                if(n<=0){ok=n==0&&esp_http_client_is_complete_data_received(client);break;}
                std::lock_guard lock(mutex);if(token!=epoch)break;
                size_t tail=(head+used)%capacity,first=std::min<size_t>(n,capacity-tail);
                memcpy(ring+tail,block.data(),first);memcpy(ring,block.data()+first,n-first);used+=n;
            }
            if(client){esp_http_client_close(client);esp_http_client_cleanup(client);}
            {std::lock_guard lock(mutex);if(token==epoch){eof=true;networkError=!ok;}}
        }
    }
    int read(uint32_t token,uint8_t *out,size_t n){
        for(;;){
            {
                std::lock_guard lock(mutex);if(token!=epoch || url.empty())return -1;
                size_t count=std::min(used,n);
                if(count){size_t first=std::min(count,capacity-head);memcpy(out,ring+head,first);memcpy(out+first,ring,count-first);head=(head+count)%capacity;used-=count;return count;}
                if(eof)return networkError?-2:0;
            }
            vTaskDelay(pdMS_TO_TICKS(4));
        }
    }
    bool output(uint32_t token,int16_t *pcm,size_t n){
        for(size_t pos=0;pos<n;){
            bool wait=false;
            {
                // Same ordering as TTS: output guard, then this engine's state.
                std::lock_guard audioLock(watchAudioMutex);
                std::unique_lock lock(mutex);
                if(token!=epoch || url.empty())return false;
                wait=pause||suspended;
                if(!wait){
                    size_t count=std::min<size_t>(441,n-pos);
                    int16_t silent[441]{};
                    bool mute=muted;
                    lock.unlock();
                    int result=GetHAL().audioStream(mute?silent:pcm+pos,count);
                    lock.lock();
                    if(token!=epoch)return false;
                    if(result<0){message("Speaker unavailable");stop("Speaker unavailable");return false;}
                    if(result>0){if(!hadAudio)printf("[WatchMusic] decoded PCM -> HAL, volume=%d, muted=%d\n",volume,int(muted));pos+=count;hadAudio=true;message(volume?"Watch speaker":"Volume is zero");}
                    else wait=true;
                }
            }
            if(wait)vTaskDelay(pdMS_TO_TICKS(8));
        }
        return true;
    }
    void decodeLoop(){
        std::array<int16_t,8192> converted{};
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            uint32_t token;
            {std::lock_guard lock(mutex);token=epoch;if(url.empty())continue;}
            watchaudio::Converter converter;
            auto result=watchaudio::decode([&](uint8_t *out,size_t n){return read(token,out,n);},
                [&](const int16_t *pcm,size_t frames,int hz,int channels){
                    auto n=converter.convert(pcm,frames,hz,channels,converted.data());
                    return output(token,converted.data(),n);
                });
            if(result==watchaudio::Result::End){
                // Flush DMA once at EOF. Never insert silence between music frames.
                memset(converted.data(),0,1764*sizeof(int16_t));
                if(!output(token,converted.data(),1764))continue;
            }
            std::lock_guard lock(mutex);if(token!=epoch)continue;
            finished=true;
            switch(result){
                case watchaudio::Result::End:message("Finished");break;
                case watchaudio::Result::Unsupported:stop("Use MP3/WAV or HA Play media");break;
                case watchaudio::Result::Network:stop("Audio URL unavailable");break;
                case watchaudio::Result::Truncated:stop("Incomplete audio stream");break;
                default:break;
            }
        }
    }
};
Engine& Engine::engine(){static Engine e;return e;}
Engine& e(){return Engine::engine();}
}
WatchMusic::WatchMusic(){instance=this;state=MEDIA_PLAYER_STATE_IDLE;}
MediaPlayerTraits WatchMusic::get_traits(){
    MediaPlayerTraits traits;
    traits.set_supports_pause(true);
    // HA's standard media proxy resolves and converts sources to this format.
    traits.get_supported_formats().push_back({"mp3",44100,1,MediaPlayerFormatPurpose::PURPOSE_DEFAULT,2,128});
    traits.get_supported_formats().push_back({"mp3",44100,1,MediaPlayerFormatPurpose::PURPOSE_ANNOUNCEMENT,2,128});
    return traits;
}
bool WatchMusic::is_muted() const {std::lock_guard lock(e().mutex);return e().muted;}
void WatchMusic::attach(media_source::MediaSource *source){e().stream=source;source->set_listener(&e());}
bool WatchMusic::streaming() const {std::lock_guard lock(e().mutex);return e().live;}
void WatchMusic::expectProxy(bool pending){std::lock_guard lock(e().mutex);e().proxyPending=pending;}
bool WatchMusic::direct() const {std::lock_guard lock(e().mutex);return e().direct;}
void WatchMusic::interrupt(){std::lock_guard lock(e().mutex);e().suspended=true;}
void WatchMusic::resetSource(){std::lock_guard lock(e().mutex);if(!e().live)e().stop("Send music from HA");e().direct=e().proxy=e().proxyPending=false;e().mirrorUrl.clear();}
bool WatchMusic::request(watchha::Op op,int value){
    std::unique_lock lock(e().mutex);
    if(op==watchha::PlayerVolume){
        if(value<0||value>100)return false;
        e().volume=value;e().muted=false;GetHAL().setSpeakerVolume(value,true);return true;
    }
    if(e().live && (op==watchha::Play || op==watchha::Previous || op==watchha::Next)){
        lock.unlock(); // media sources can call report_state synchronously
        e().stream->handle_command(op==watchha::Next?MediaSourceCommand::NEXT:op==watchha::Previous?MediaSourceCommand::PREVIOUS:
                                    value?MediaSourceCommand::PLAY:MediaSourceCommand::PAUSE);
        return true;
    }
    if(op!=watchha::Play)return false;
    if(e().url.empty())return false;
    if(value && e().finished){auto url=e().url;return e().start(url,e().direct);}
    e().pause=!value;return true;
}
void WatchMusic::control(const MediaPlayerCall &call){
    std::unique_lock lock(e().mutex);
    if(call.get_volume().has_value()){
        e().volume=std::clamp(int(std::lround(*call.get_volume()*100)),0,100);
        GetHAL().setSpeakerVolume(e().volume,true);
    }
    if(call.get_media_url().has_value()){
        if(e().live){printf("[WatchMusic] HTTP skipped: Sendspin active\n");return;}
        bool proxy=e().proxyPending;e().proxyPending=false;
        if(e().start(*call.get_media_url(),!proxy))e().proxy=proxy;
        else printf("[WatchMusic] rejected unsupported audio source\n");
    }
    if(e().live && call.get_command().has_value()){
        const auto cmd=*call.get_command();
        if(cmd==MEDIA_PLAYER_COMMAND_PAUSE || cmd==MEDIA_PLAYER_COMMAND_TOGGLE ||
           cmd==MEDIA_PLAYER_COMMAND_PLAY || cmd==MEDIA_PLAYER_COMMAND_STOP){
            lock.unlock();
            e().stream->handle_command(cmd==MEDIA_PLAYER_COMMAND_STOP?MediaSourceCommand::STOP:
                                       cmd==MEDIA_PLAYER_COMMAND_PLAY?MediaSourceCommand::PLAY:MediaSourceCommand::PAUSE);
            return;
        }
    }
    if(call.get_command().has_value())switch(*call.get_command()){
        case MEDIA_PLAYER_COMMAND_PLAY:
            if(e().finished){auto url=e().url;e().start(url,e().direct);}else e().pause=false;
            break;
        case MEDIA_PLAYER_COMMAND_PAUSE:e().pause=true;break;
        case MEDIA_PLAYER_COMMAND_TOGGLE:e().pause=!e().pause;break;
        case MEDIA_PLAYER_COMMAND_STOP:e().stop("Stopped");break;
        case MEDIA_PLAYER_COMMAND_MUTE:e().muted=true;break;
        case MEDIA_PLAYER_COMMAND_UNMUTE:e().muted=false;break;
        case MEDIA_PLAYER_COMMAND_VOLUME_UP:case MEDIA_PLAYER_COMMAND_VOLUME_DOWN:
            e().volume=std::clamp(e().volume+(*call.get_command()==MEDIA_PLAYER_COMMAND_VOLUME_UP?5:-5),0,100);
            GetHAL().setSpeakerVolume(e().volume,true);break;
        default:e().message("Use HA to select a track");break;
    }
}
void WatchMusic::update(bool online,bool voice,bool opened,bool bound,bool present,bool playing,const std::string &source){
    std::unique_lock lock(e().mutex);
    e().setup();e().opened=opened;e().online=online;e().suspended=voice;
    if(!voice)e().volume=GetHAL().getSpeakerVolume();
    if(e().live){/* Sendspin is paced by its server, never by a linked HTTP URL. */}
    else if(!online){if(!e().url.empty())e().stop("HA offline");e().direct=e().proxy=e().proxyPending=false;}
    else if(e().proxy){
        if(!present || !source.starts_with("media-source://")){e().stop("Track changed");e().proxy=false;}
        else e().pause=!playing;
    }
    else if(!e().direct){
        if(!present){if(!e().url.empty())e().stop("Entity unavailable");}
        else if(opened || playing || !e().url.empty()){
            if(watchaudio::playableUrl(source)){
                if(e().url!=source && playing)e().start(source,false);
                e().pause=!playing;
                e().mirrorUrl=source;
            }else{
                if(!e().url.empty())e().stop("Send music to Watch Speaker in HA");
                else e().message(playing?"Send music to Watch Speaker in HA":"Ready - Watch speaker");
            }
        }
    }
    if(!e().live&&online&&e().ready&&!bound&&e().url.empty()&&!e().direct)e().message("Send music from HA");
    auto next=(!e().live && (e().url.empty()||e().finished)) || !online?MEDIA_PLAYER_STATE_IDLE:
        e().pause||e().suspended?MEDIA_PLAYER_STATE_PAUSED:MEDIA_PLAYER_STATE_PLAYING;
    float level=e().volume/100.0f;
    if(state!=next||volume!=level||publishedMute_!=e().muted){
        const bool changedVolume=volume!=level || state==MEDIA_PLAYER_STATE_NONE;
        const bool changedMute=publishedMute_!=e().muted || state==MEDIA_PLAYER_STATE_NONE;
        state=next;volume=level;publishedMute_=e().muted;
        const bool mute=e().muted;
        lock.unlock();
        if(e().stream && changedVolume)e().stream->notify_volume_changed(level);
        if(e().stream && changedMute)e().stream->notify_mute_changed(mute);
        publish_state();
    }
}
void WatchMusic::display(watchha::Snapshot &s) const {
    std::lock_guard lock(e().mutex);
    // Native output is available after API pairing even without a remote entity.
    bool local=e().direct || !(s.bound&2);
    s.localMusic=local;
    if(local || s.volume<0)s.volume=e().volume;
    if(e().online && (local || s.available&2))s.available|=2;
    if(local && e().online){s.bound|=2;snprintf(s.title,sizeof(s.title),"%s","Watch Speaker");s.artist[0]=0;}
    if(local)s.playing=e().online&&(e().live||!e().url.empty())&&!e().pause&&!e().suspended&&!e().finished;
    snprintf(s.musicStatus,sizeof(s.musicStatus),"%s",e().suspended?"Paused for HA Bot":e().muted?"Muted":e().pause?"Paused":e().status);
}
}
