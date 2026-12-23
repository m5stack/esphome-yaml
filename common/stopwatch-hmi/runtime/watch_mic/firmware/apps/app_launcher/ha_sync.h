// SPDX-License-Identifier: MIT
#pragma once
#include "watch_ha.h"
#include <cstdio>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace watchha {
// Keep HA's actual state separate from the optimistic UI. A service reply is
// not an entity-state update. On timeout expose the latest report, even if the
// lamp quantized the request and never sends another event.
struct LightPending {
    bool active=false, confirmed=false, power=false;
    uint8_t brightness=0; // zero means a power-only request
    uint32_t since=0;

    void start(bool on, uint8_t pct, uint32_t now) {
        *this={true,false,on,pct,now};
    }
    void expire(uint32_t now) {
        if(active && now-since >= (confirmed ? 750u : 3500u)) *this={};
    }
    void report(const Snapshot& actual, bool brightnessEvent, uint32_t now) {
        expire(now);
        if(!active || confirmed || actual.lit!=power) return;
        if(brightness ? actual.brightness!=brightness : brightnessEvent) return;
        confirmed=true;
        since=now;
    }
    View visible(View actual) const {
        if(active) {
            actual.state.lit=power;
            if(brightness) actual.state.brightness=brightness;
        }
        return actual;
    }
};

inline bool hasState(const std::string& v){
    return !v.empty() && v!="None" && v!="unknown" && v!="unavailable" && v!="null";
}
inline int volumePercent(const std::string& v){
    char *end=nullptr;
    const float f=std::strtof(v.c_str(),&end);
    return !v.empty() && !*end && f>=0 && f<=1 ? int(std::lround(f*100)) : -1;
}
// Speed and power are separate HA state reports. A remembered percentage
// from a stopped fan must not acknowledge the new power-on request.
struct FanPending {
    int power=-1, level=0;
    uint32_t since=0;
    bool confirmed=false, starting=false;
    void expire(uint32_t ms){
        if(power>=0 && ms-since>=(confirmed?750u:3500u))*this={};
    }
    void startPower(bool on,uint32_t ms){*this={int(on),0,ms,false,on};}
    void startSpeed(int pct,bool actualOn,uint32_t ms){
        expire(ms);
        const bool wake=!actualOn || power==0 || (starting && !confirmed);
        *this={1,pct/25,ms,false,wake};
    }
    const char* speedService(bool actualOn) const {
        return starting || !actualOn ? "fan.turn_on" : "fan.set_percentage";
    }
    void report(const Snapshot& actual,uint32_t ms){
        expire(ms);
        if(power<0 || confirmed || actual.fan!=power || (level && actual.speed!=level))return;
        confirmed=true;since=ms;
    }
    void display(Snapshot& s) const {
        if(power>=0)s.fan=power;
        if(level)s.speed=level;
    }
};
struct LevelPending {
    int target=-1;
    uint32_t since=0;
    bool confirmed=false;
    void report(int pct,uint32_t ms){
        if(pct<0){*this={};return;}
        if(pct==target && !confirmed){confirmed=true;since=ms;}
    }
    void expire(uint32_t ms){if(target>=0 && ms-since>=(confirmed?750u:3500u))*this={};}
};
// The bound player's transport remains valid when its audio URL is unavailable.
// Only native direct playback routes controls exclusively to the watch.
struct MusicAction {
    bool handled=false, applyLocal=false, localOnly=false;
    const char *service=nullptr, *key=nullptr;
    std::string value;
};
inline bool isSelfMediaBinding(const std::string& source,const std::string& speaker){return !source.empty() && source==speaker;}
struct OutputRoute {
    uint32_t call=0,since=0;
    unsigned attempts=0;
    bool accepted=false;
    bool ready(uint32_t ms) const {return !accepted && attempts<3 && (!attempts || ms-since>=10000u);}
    void begin(uint32_t id,uint32_t ms){call=id;since=ms;++attempts;}
    bool finish(uint32_t id,bool success){if(call!=id)return false;call=0;accepted=success;return true;}
};
struct SpeakerMediaAction {
    bool ready=false;
    std::string entity,mediaId,mediaType;
};
inline SpeakerMediaAction speakerMediaAction(const std::string& entity,const std::string& mediaId,const std::string& mediaType){
    if(entity.size()<=13 || entity.size()>100 || !entity.starts_with("media_player.") ||
       entity.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_",13)!=std::string::npos ||
       mediaId.empty() || mediaId.size()>512 || !mediaId.starts_with("media-source://")) return {};
    return {true,entity,mediaId,mediaType.empty()?"music":mediaType};
}
inline MusicAction musicAction(Op op,int value,bool local){
    switch(op){
    case Play:return {true,true,local,value?"media_player.media_play":"media_player.media_pause",nullptr,{}};
    case PlayerVolume:return {true,true,local,"media_player.volume_set","volume_level",
        std::to_string(std::clamp(value,0,100)/100.0f)};
    case Previous:return {true,false,local,"media_player.media_previous_track",nullptr,{}};
    case Next:return {true,false,local,"media_player.media_next_track",nullptr,{}};
    default:return {};
    }
}
// Keep user targets through delayed entity reports. The service response alone
// does not confirm either playback or volume. Native mode confirms locally.
struct MusicPending {
    bool local=true;
    LevelPending playback,volume;
    void clear(){playback={};volume={};}
    void setLocal(bool next){if(local!=next){clear();local=next;}}
    void start(Op op,int value,uint32_t ms){
        if(op==Play)playback={value!=0,ms,false};
        if(op==PlayerVolume)volume={std::clamp(value,0,100),ms,false};
    }
    void reportPlaying(bool actual,uint32_t ms){if(!local)playback.report(actual,ms);}
    void reportVolume(int actual,uint32_t ms){if(!local)volume.report(actual,ms);}
    void confirmLocal(const Snapshot &actual,uint32_t ms){
        if(local){playback.report(actual.playing,ms);volume.report(actual.volume,ms);}
    }
    void expire(uint32_t ms){playback.expire(ms);volume.expire(ms);}
    bool playing(bool actual)const{return !local&&playback.target>=0?playback.target!=0:actual;}
    void display(Snapshot &s)const{
        if(s.localMusic!=local)return;
        if(playback.target>=0)s.playing=playback.target;
        if(volume.target>=0)s.volume=volume.target;
    }
};
// Accept only the local HA proxy for the selected entity. Never follow an
// arbitrary player URL, log the access token or send it to a second host.
inline bool localPicture(const std::string& v,const std::string& id,bool music){
    const std::string prefix=(music?"/api/media_player_proxy/":"/api/camera_proxy/")+id+"?";
    if(v.size()>768 || !v.starts_with(prefix) || v.size()==prefix.size())return false;
    if(v.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-=.&%~",prefix.size())!=std::string::npos)return false;
    const auto token=v.find("token=",prefix.size());
    return token!=std::string::npos && (v[token-1]=='?' || v[token-1]=='&') && token+6<v.size() && v[token+6]!='&';
}
// ES8311 mono PCM, 20 ms at 44.1 kHz -> 20 ms at 16 kHz. Integrate fractional
// sample coverage, then reject the DC offset before measuring speech peaks.
struct MicFrame {
    int dc=0;
    int convert(const int16_t* in,int16_t (&out)[320]){
        int peak=0;
        for(int i=0;i<320;++i){
            const int end=(i+1)*441;
            int sum=0;
            for(int pos=i*441;pos<end;){
                const int j=pos/160,next=std::min(end,(j+1)*160);
                sum+=in[j]*(next-pos);pos=next;
            }
            const int sample=sum/441;
            dc+=(sample*256-dc)/40;
            const int filtered=std::clamp(sample-dc/256,-32768,32767);
            out[i]=int16_t(filtered);peak=std::max(peak,std::abs(filtered));
        }
        return peak;
    }
};
// 16 kHz mono PCM -> the factory codec's 44.1 kHz mono input. Keep the
// fractional phase across packet boundaries, including the final short block.
struct VoiceResampler {
    int phase=0,previous=0;
    size_t convert(const int16_t* input,size_t n,int16_t* out){
        size_t k=0;
        for(size_t i=0;i<n;++i){
            int next=input[i];
            for(;phase<441;phase+=160)out[k++]=previous+(next-previous)*phase/441;
            phase-=441;previous=next;
        }
        return k;
    }
};

// A missing pipeline acknowledgement must not hold the mic for a full conversation timeout.
inline bool assistTimedOut(bool listening, uint32_t now, uint32_t lastProgress){
    return now-lastProgress >= (listening ? 30000u : 10000u);
}

// This watches ESPHome poll progress, NOT HA response time. Arm only on a user tap.
// An independent task must never wait on a lock potentially held by loopTask.
struct AssistHeartbeat {
    std::atomic<uint32_t> last{0};
    void update(bool active,uint32_t ms){last.store(active ? (ms ? ms : UINT32_MAX) : 0);}
    bool stalled(uint32_t sampled,uint32_t ms) const {
        return sampled && ms-sampled>=20000u && sampled==last.load();
    }
};

// IDLE can precede deferred ESPHome events. Never turn a single idle sample
// or an empty TTS response into an immediate failure.
struct AssistCompletion {
    enum Result { Waiting, Replied, Done, NoResponse };
    bool intent=false, ended=false, idle=false;
    uint32_t idleAt=0;
    Result check(bool running,bool reply,uint32_t ms){
        if(running){idle=false;return Waiting;}
        if(!idle){idle=true;idleAt=ms;}
        if(ms-idleAt<2500 && (!ended || (!reply && !intent)))return Waiting;
        return reply?Replied:intent?Done:NoResponse;
    }
};
inline std::string voiceProblem(const std::string& code){
    if(code=="stt-no-text-recognized" || code=="stt-no-speech" || code=="no-speech-detected")return "No speech heard";
    if(code=="stt-provider-missing" || code=="stt-engine-missing")return "HA STT engine missing";
    if(code=="stt-provider-unsupported-metadata")return "Check STT language / format";
    if(code=="stt-stream-failed")return "HA STT stream failed";
    if(code=="stt-timeout")return "HA STT timed out";
    if(code.starts_with("stt-"))return "HA recognition failed";
    if(code.starts_with("tts-"))return "Check HA text-to-speech";
    if(code.starts_with("intent-"))return "Check HA conversation";
    if(code=="failed-to-start" || code.starts_with("pipeline-"))return "Check HA Assist pipeline";
    if(code=="not-connected")return "Assist disconnected";
    if(code.starts_with("mic-"))return "Microphone unavailable";
    return code.empty()?"Check HA Assist logs":code.substr(0,30);
}

// ESPHome and libc both use the POSIX sign convention: west of UTC is positive.
inline std::string libcTimezone(int32_t westSeconds) {
    if(westSeconds < -86400 || westSeconds > 86400) return {};
    const int magnitude=westSeconds<0 ? -westSeconds : westSeconds;
    char tz[24];
    std::snprintf(tz,sizeof(tz),"UTC%c%d:%02d:%02d",westSeconds<0?'-':'+',
                  magnitude/3600,magnitude/60%60,magnitude%60);
    return tz;
}
} // namespace watchha
