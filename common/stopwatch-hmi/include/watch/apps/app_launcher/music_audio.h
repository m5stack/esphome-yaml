// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <minimp3.h>

namespace watchaudio {
// Bounded-memory PCM conversion, preserving interpolation phase across packets.
struct Converter {
    int phase=0, previous=0, rate=0;
    size_t convert(const int16_t *in,size_t frames,int hz,int channels,int16_t *out){
        if(rate!=hz){phase=previous=0;rate=hz;}
        size_t used=0;
        for(size_t i=0;i<frames;++i){
            int next=in[i*channels];
            if(channels==2)next=(next+int(in[i*2+1]))/2;
            for(;phase<44100;phase+=hz)out[used++]=int16_t(previous+(next-previous)*int64_t(phase)/44100);
            phase-=44100;previous=next;
        }
        return used;
    }
};
inline bool playableUrl(const std::string &s){
    size_t start=s.starts_with("http://")?7:s.starts_with("https://")?8:0;
    if(!start || s.size()<=start || s.size()>4096 || s.find_first_of("\r\n\t ")!=std::string::npos)return false;
    auto end=s.find_first_of("/?#",start);
    auto host=s.substr(start,end-start);
    return !host.empty() && host.find('@')==std::string::npos;
}
enum class Result { End, Cancelled, Network, Unsupported, Truncated };
inline uint32_t le32(const uint8_t *p){return p[0]|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
inline uint16_t le16(const uint8_t *p){return p[0]|uint16_t(p[1])<<8;}

// Read returns positive bytes, 0 on EOF, -1 on cancellation, -2 on network error.
// PCM callback accepts interleaved signed 16-bit samples and may cancel playback.
template<class Read,class Pcm> Result decode(Read read,Pcm pcm){
    std::array<uint8_t,8192> bytes{};
    size_t used=0;
    int last=1;
    auto exact=[&](uint8_t *dst,size_t n){
        while(n){int k=read(dst,n);if(k<=0){last=k;return false;}dst+=k;n-=k;}return true;
    };
    auto failure=[&](){return last==-1?Result::Cancelled:last==-2?Result::Network:Result::Truncated;};
    auto skip=[&](uint32_t n){while(n){size_t k=std::min<size_t>(n,bytes.size());if(!exact(bytes.data(),k))return false;n-=k;}return true;};
    if(!exact(bytes.data(),4))return failure();
    if(!memcmp(bytes.data(),"RIFF",4)){
        if(!exact(bytes.data(),8))return failure();
        if(memcmp(bytes.data()+4,"WAVE",4))return Result::Unsupported;
        int channels=0,rate=0;bool format=false;
        for(int chunk=0;chunk<128;++chunk){
            uint8_t hdr[8];if(!exact(hdr,8))return failure();
            uint32_t n=le32(hdr+4);
            if(!memcmp(hdr,"fmt ",4)){
                uint8_t fmt[16];if(n<16||n>1024*1024)return Result::Unsupported;
                if(!exact(fmt,16))return failure();
                channels=le16(fmt+2);rate=le32(fmt+4);
                if(le16(fmt)!=1 || le16(fmt+14)!=16 || channels<1 || channels>2 || rate<8000 || rate>48000 || le16(fmt+12)!=channels*2)return Result::Unsupported;
                format=true;if(!skip(n-16+(n&1)))return failure();
            }else if(!memcmp(hdr,"data",4)){
                if(!format)return Result::Unsupported;
                // ffmpeg's streaming WAV uses an unspecified (0xffffffff) length.
                bool unlimited=n>=0xffff0000u;
                while(unlimited || n){
                    size_t want=unlimited?2048:std::min<uint32_t>(n,2048);
                    size_t got=0;
                    while(got<want){last=read(bytes.data()+got,want-got);if(last<=0)break;got+=last;}
                    if(got%(channels*2))return Result::Truncated;
                    if(got && !pcm(reinterpret_cast<int16_t*>(bytes.data()),got/(channels*2),rate,channels))return Result::Cancelled;
                    if(last<0)return failure();
                    if(got<want)return unlimited?Result::End:Result::Truncated;
                    if(!unlimited)n-=got;
                }
                return Result::End;
            }else{
                if(n>16*1024*1024)return Result::Unsupported;
                if(!skip(n+(n&1)))return failure();
            }
        }
        return Result::Unsupported;
    }
    // ID3v2 tags may span many network reads and must not reach the MP3 decoder.
    if(!memcmp(bytes.data(),"ID3",3)){
        if(!exact(bytes.data()+4,6))return failure();
        for(int i=6;i<10;++i)if(bytes[i]&128)return Result::Unsupported;
        uint32_t size=(uint32_t(bytes[6])<<21)|(uint32_t(bytes[7])<<14)|(uint32_t(bytes[8])<<7)|bytes[9];
        if(size>16*1024*1024)return Result::Unsupported;
        if(!skip(size))return failure();
        used=0;
    }else used=4;
    mp3dec_t decoder;mp3dec_init(&decoder);
    std::array<int16_t,MINIMP3_MAX_SAMPLES_PER_FRAME> samples{};
    bool eof=false,played=false;size_t skipped=0;
    for(;;){
        while(!eof && used<bytes.size()){
            int k=read(bytes.data()+used,bytes.size()-used);
            if(k<0){last=k;return failure();}
            if(k==0)eof=true;else used+=k;
        }
        if(!used)return played?Result::End:Result::Unsupported;
        mp3dec_frame_info_t info{};
        int frames=mp3dec_decode_frame(&decoder,bytes.data(),int(used),samples.data(),&info);
        if(info.frame_bytes<=0)return played&&eof?Result::End:Result::Unsupported;
        if(frames){
            if(info.layer!=3 || info.hz<8000 || info.hz>48000 || info.channels<1 || info.channels>2)return Result::Unsupported;
            if(!pcm(samples.data(),frames,info.hz,info.channels))return Result::Cancelled;
            played=true;skipped=0;
        }else skipped+=info.frame_bytes;
        if(skipped>128*1024)return Result::Unsupported;
        used-=info.frame_bytes;memmove(bytes.data(),bytes.data()+info.frame_bytes,used);
    }
}
}
