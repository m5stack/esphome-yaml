// SPDX-License-Identifier: MIT
// Hardware access lives outside the ESPHome translation units. Only the image
// worker performs HTTP or image decoding; neither can block the LVGL task.
#include "watch_ha.h"
#include "camera_preview.h"
#include "camera_lane.h"
#include <cstdio>
#include <hal/hal.h>
#include <M5GFX.h>
#include <esp_http_client.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <lwip/inet.h>
#include <memory>
#include <mutex>

namespace watchha {
bool captureMic(std::vector<int16_t> &samples) {
    GetHAL().audioRecord(samples, 20);
    return samples.size() == 882;
}
namespace {
constexpr int limit = 768 * 1024;
std::mutex imageLock;
std::string host, path;
uint32_t revision = 0, artRevision = 0, cameraReads = 0;
bool isCover = false;
bool failed = false, running = false, ready = false;
std::unique_ptr<lgfx::LGFX_Sprite> frame;

// Inspect dimensions before decoding into a fixed-size PSRAM sprite.
bool pngDimensions(const uint8_t* b,int n,int& w,int& h){
    if(n<33 || memcmp(b,"\x89PNG\r\n\x1a\n",8) || memcmp(b+12,"IHDR",4) ||
       b[16] || b[17] || b[20] || b[21] || b[28])return false;
    w=b[18]*256+b[19];h=b[22]*256+b[23];
    return w>=16 && h>=16 && w<=2048 && h<=2048 && w*h<=2073600;
}
bool dimensions(const uint8_t *b, int n, int &w, int &h) {
    if (n < 12 || b[0]!=0xff || b[1]!=0xd8) return false;
    for (int i=2; i+4<=n;) {
        if (b[i++]!=0xff) return false;
        while (i<n && b[i]==0xff) ++i;
        if (i+3>n) return false;
        int marker=b[i++], len=b[i]*256+b[i+1];
        if (len<2 || len>n-i || marker==0xda) return false;
        if (marker==0xc0 && len>=8) {
            h=b[i+3]*256+b[i+4]; w=b[i+5]*256+b[i+6];
            return w>=16 && h>=16 && w<=2048 && h<=2048 && w*h<=2073600;
        }
        i+=len;
    }
    return false;
}
// One HTTP client per binding. Never reuse a connection across a page, HA
// peer, picture token or artwork change. A bad/partial response closes it.
struct ImageHttp {
    esp_http_client_handle_t client=nullptr;
    void close(){if(client){esp_http_client_cleanup(client);client=nullptr;}}
    ~ImageHttp(){close();}
    bool begin(const std::string& peer,const std::string& resource,bool music,bool fallback){
        in_addr ip{};
        if(inet_pton(AF_INET,peer.c_str(),&ip)!=1)return false;
        const uint32_t addr=ntohl(ip.s_addr);
        if((addr>>24)!=10 && (addr>>20)!=0xac1 && (addr>>16)!=0xc0a8)return false;
        const auto url="http://"+peer+":8123"+resource+
            (music?"":fallback?"&width=466&height=466":"&width=240&height=240");
        esp_http_client_config_t cfg{};
        cfg.url=url.c_str();cfg.timeout_ms=music?6500:2000;cfg.disable_auto_redirect=true;
        cfg.buffer_size=4096;cfg.buffer_size_tx=1024;
        client=esp_http_client_init(&cfg);
        return client!=nullptr;
    }
    int read(uint8_t* buf,int capacity,bool music){
        const auto deadline=esp_timer_get_time()+(music?9500000:4000000);
        if(esp_http_client_open(client,0)!=ESP_OK)return 0;
        const auto len=esp_http_client_fetch_headers(client);
        if(esp_http_client_get_status_code(client)!=200 || len<0 || len>capacity)return 0;
        int used=0;
        while(used<capacity && esp_timer_get_time()<deadline){
            const int count=esp_http_client_read(client,reinterpret_cast<char*>(buf+used),std::min(4096,capacity-used));
            if(count<=0)break;
            used+=count;
            if(esp_http_client_is_complete_data_received(client))break;
        }
        return esp_http_client_is_complete_data_received(client) && (!len || len==used)?used:0;
    }
};
using Sprite=std::unique_ptr<lgfx::LGFX_Sprite>;
bool decodeImage(Sprite& out,const uint8_t* buf,int n,bool music){
    int w=0,h=0;
    const bool png=music && pngDimensions(buf,n,w,h);
    if(!png && !dimensions(buf,n,w,h))return false;
    const int side=music?coverSide:preview::side;
    if(!out){
        out.reset(new (std::nothrow) lgfx::LGFX_Sprite());
        if(!out)return false;
        out->setPsram(true);out->setColorDepth(16);
        if(!out->createSprite(side,side)){out.reset();return false;}
    }
    constexpr auto center=lgfx::datum_t::middle_center;
    const int edge=std::min(w,h);
    if(!music && edge<=side){
        // Avoid an affine transform per JPEG block on the common 480x270 input.
        if(!out->drawJpg(buf,n,0,0,edge,edge,0,0,1.0f,1.0f,center))return false;
        preview::expand(static_cast<uint16_t*>(out->getBuffer()),edge);
        return true;
    }
    const float scale=float(side)/edge;
    out->fillSprite(0);
    return png?out->drawPng(buf,n,0,0,side,side,0,0,scale,scale,center)
              :out->drawJpg(buf,n,0,0,side,side,0,0,scale,scale,center);
}
using Compressed=std::unique_ptr<uint8_t,decltype(&heap_caps_free)>;
Compressed jpegBuffer(int size){
    return Compressed(static_cast<uint8_t*>(heap_caps_malloc(size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)),heap_caps_free);
}
bool currentImage(uint32_t rev){std::lock_guard lock(imageLock);return rev==revision;}
void imageLoop(){
    for(;;){
        std::string peer,resource;uint32_t rev,reads;bool music;
        {
            std::lock_guard lock(imageLock);
            if(path.empty()){running=false;return;}
            peer=host;resource=path;rev=revision;music=isCover;reads=cameraReads;
        }
        const int capacity=music?limit:limit/2;
        auto buf=jpegBuffer(capacity);
        Compressed spare(nullptr,heap_caps_free);
        ImageHttp http;
        Sprite next;
        unsigned failures=0,frames=0;
        bool fallback=false;
        auto window=esp_timer_get_time();
        int64_t net=0,decode=0;
        // Only the decoder touches next and the timing accumulators. Music
        // covers and the low-memory fallback use this same routine inline.
        auto process=[&](preview::JpegJob job){
            const auto begin=esp_timer_get_time();
            {
                std::lock_guard lock(imageLock);
                if(rev!=revision)return false;
                if(!next && !ready)next=std::move(frame);
            }
            const bool ok=job.size>0 && decodeImage(next,job.bytes,job.size,music);
            const auto end=esp_timer_get_time();
            uint32_t taken;
            {
                std::lock_guard lock(imageLock);
                if(rev!=revision)return false;
                failed=!ok;
                if(ok){frame.swap(next);ready=true;}
                taken=cameraReads;
            }
            if(!music && ok){
                ++frames;net+=job.networkUs;decode+=end-begin;
                if(end-window>=5000000){
                    printf("[WatchCamera] frames=%u window_ms=%lu http_ms=%lu decode_ms=%lu ui_reads=%lu\n",frames,
                           (unsigned long)((end-window)/1000),(unsigned long)(net/frames/1000),
                           (unsigned long)(decode/frames/1000),(unsigned long)(taken-reads));
                    frames=0;net=decode=0;window=end;reads=taken;
                }
            }
            return ok;
        };
        preview::DecodeLane lane(process);
        bool parallel=false;
        if(!music && buf){
            spare=jpegBuffer(capacity);
            if(spare)parallel=xTaskCreatePinnedToCore([](void* ctx){
                static_cast<decltype(lane)*>(ctx)->run();
                vTaskDelete(nullptr);
            },"haCamDecode",12288,&lane,2,nullptr,1)==pdPASS;
            if(!parallel)spare.reset();
            printf("[WatchCamera] pipeline=%s\n",parallel?"A-dual":"serial-fallback");
        }
        auto result=[&](bool ok){
            if(ok){failures=0;return;}
            http.close();
            if(++failures>=2)fallback=!fallback;
        };
        auto delay=[&](uint32_t ms){
            while(ms && currentImage(rev)){
                const auto step=std::min<uint32_t>(ms,40);
                vTaskDelay(std::max<TickType_t>(1,pdMS_TO_TICKS(step)));ms-=step;
            }
        };
        while(currentImage(rev)){
            bool ok=false;
            if(parallel && lane.collect(false,ok)){
                result(ok);
                if(!ok){delay(preview::waitMs(0,failures));continue;}
            }
            const auto start=esp_timer_get_time();
            int n=0;
            if(buf && (http.client || http.begin(peer,resource,music,fallback)))
                n=http.read(buf.get(),capacity,music);
            const auto received=esp_timer_get_time();
            if(!currentImage(rev))break;
            // HTTP for N+1 runs concurrently with decode of N. No second HTTP
            // request is opened, and the producer cannot lap the decoder.
            if(parallel && lane.collect(true,ok))result(ok);
            if(!currentImage(rev))break;
            const preview::JpegJob job{buf.get(),n,received-start};
            if(parallel && n>0){
                lane.submit(job);buf.swap(spare);
            }else{
                result(process(job));
                if(music){
                    std::lock_guard lock(imageLock);
                    if(rev==revision){running=false;return;}
                    break;
                }
            }
            if(!buf)break;
            delay(preview::waitMs((esp_timer_get_time()-start)/1000,failures));
        }
        // Keep the worker's stack context, buffers and sprite alive until it
        // acknowledges shutdown, including on pause/rebind during decode.
        if(parallel)lane.close();
        if(!buf)delay(500);
    }
}
}
void setImage(const std::string &peer, const std::string &resource,bool music,uint32_t art) {
    std::lock_guard lock(imageLock);
    if (peer==host && resource==path && isCover==music && art==artRevision) return;
    ++revision;isCover=music;artRevision=art;host=peer; path=resource; frame.reset(); ready=failed=false;
    if (path.empty() || running) return;
    running=xTaskCreatePinnedToCore([](void*){imageLoop(); vTaskDelete(nullptr);},"haImage",12288,nullptr,2,nullptr,0)==pdPASS;
    failed=!running;
}
bool cameraFailed(){std::lock_guard lock(imageLock); return failed;}
bool photo(uint8_t *dest,bool music,uint32_t art) {
    std::lock_guard lock(imageLock);
    if (!ready || !frame || music!=isCover || art!=artRevision) return false;
    const int side=music?coverSide:466;
    // LGFX sprite memory is swapped RGB565; LVGL 9 uses native little endian.
    auto src = static_cast<const uint16_t *>(frame->getBuffer());
    auto out = reinterpret_cast<uint16_t *>(dest);
    for (int i = 0; i < side * side; ++i) out[i] = __builtin_bswap16(src[i]);
    ready=false;
    if(music)frame.reset();else ++cameraReads;
    return true;
}
}
