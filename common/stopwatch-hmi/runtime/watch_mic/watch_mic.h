#pragma once
#include <atomic>
#include "esphome/components/media_source/media_source.h"
#include "esphome/components/media_player/media_player.h"
#include "apps/app_launcher/watch_ha.h"
#include "esphome/components/microphone/microphone.h"
#include "esphome/components/speaker/speaker.h"
#include <mutex>
namespace esphome::watch_mic {
inline std::mutex watchAudioMutex;
class WatchMusic : public media_player::MediaPlayer {
 public:
  WatchMusic();
  void attach(media_source::MediaSource *source);
  bool streaming() const;
  void expectProxy(bool pending);
  static inline WatchMusic *instance=nullptr;
  media_player::MediaPlayerTraits get_traits() override;
  bool is_muted() const override;
  void update(bool online, bool voice, bool opened, bool bound, bool present, bool playing, const std::string &url);
  bool request(watchha::Op op,int value);
  bool direct() const;
  void interrupt();
  void display(watchha::Snapshot &snapshot) const;
  void resetSource();
 protected:
  void control(const media_player::MediaPlayerCall &call) override;
 private:
  bool publishedMute_=false;
};
class WatchSpeaker : public speaker::Speaker {
 public:
  WatchSpeaker(){instance=this;set_audio_stream_info(audio::AudioStreamInfo(16,1,16000));}
  static inline WatchSpeaker *instance=nullptr;
  void begin();
  void cancel();
  void start() override;
  void stop() override;
  size_t play(const uint8_t*,size_t) override;
  bool has_buffered_data() const override;
  std::atomic<uint32_t> played{0};
  std::atomic<bool> failed{false};
 private:
  void output();
  static constexpr size_t capacity=128*1024;
  mutable std::mutex mutex;
  TaskHandle_t task=nullptr;
  uint8_t *ring=nullptr;
  size_t head=0,used=0;
  uint32_t generation=0;
  bool enabled=false;
};
class WatchMic : public microphone::Microphone {
 public:
  WatchMic(){instance=this;audio_stream_info_=audio::AudioStreamInfo(16,1,16000);}
  void start() override;
  void stop() override;
  void capture();
  void pump();
  static inline WatchMic *instance=nullptr;
  std::atomic<uint32_t> session{0};
  std::atomic<bool> live{false};
  std::atomic<bool> task{false};
};
}
namespace watchha { void poll(); void listening(); void reply(const std::string&); void intentDone(); void speechEnd(); void error(const std::string&); void scheduleRtcSync(); }

namespace esphome::text {class Text;}
namespace watchha {using Text=esphome::text::Text; void bind(Text*,Text*,Text*,Text*,Text*,Text*);}
