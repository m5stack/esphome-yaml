#pragma once
#include <cstdint>
#include <string>

namespace watchha {
// UI snapshot, shared only between the local LVGL and ESPHome tasks.
enum Op : uint8_t { None, LightPower, Dim, FanPower, Speed, AcMode, AcPower, Target,
                    Wind, Swing, Play, Previous, Next, PlayerVolume, Speak };
struct Snapshot {
    uint32_t binding,ack;
    uint8_t bound,available,lit,brightness,fan,speed,ac,mode,temp,wind,swing,playing;
    int16_t volume=-1;
    bool localMusic=false;
    char musicStatus[48]{};
    uint32_t artRevision=0;
    char title[64],artist[64],voiceError[48],voiceCode[48];
    std::string reply;
    bool operator==(const Snapshot&) const = default;
};
struct View {
    Snapshot state{};
    bool online=false,busy=false,recording=false,failed=false,starting=false;
    uint8_t micLevel=0;
    uint32_t spoken=0,totalSpeech=0; // mono frames, total unknown until stream end
    bool audioFailed=false;
    bool operator==(const View&) const = default;
};
void network(bool connected);
constexpr int port=6053;
enum class PairStage { Closed, Waiting, Expired, Linked, Online };
struct PairInfo {
    PairStage stage=PairStage::Closed;
    bool operator==(const PairInfo&) const = default;
};
bool beginPairing();
void closePairing();
PairInfo pairingInfo();
void page(int active);
void pauseCamera(bool paused);
View read();
bool send(Op op,int value=0,int mode=0);
constexpr int coverSide=156;
bool photo(uint8_t* dest,bool cover,uint32_t artRevision);
}
