"""Adapt only the build copy of ESPHome 2026.12.2 to the factory HAL."""
from pathlib import Path
import shutil
import esphome
from esphome.components import esp32


def prepare(src, root):
    package = Path(esphome.__file__).parent
    parts = src / 'esphome/components'
    for name in ('voice_assistant/voice_assistant.cpp', 'voice_assistant/voice_assistant.h',
                 'network/util.h', 'network/util.cpp', 'mdns/mdns_component.cpp', 'esp32/core.cpp'):
        file = parts / name
        file.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(package / 'components' / name, file)
    def edit(path,old,new):
        raw=path.read_text(encoding='utf8')
        if new in raw:return
        if raw.count(old) != 1: raise ValueError(f"Incompatible ESPHome source: {path.name}. Use ESPHome 2026.12.2.")
        path.write_text(raw.replace(old,new),encoding='utf8')
    # Preserve long TTS replies (only the response, not STT input). Expose the
    # final PCM duration once HA has actually sent the stream-end event.
    va=parts/'voice_assistant'
    edit(va/'voice_assistant.cpp','      if (text.length() > 500) {\n        text.resize(497);',
         '      if (text.length() > 4096) {\n        size_t end=4093;\n        while ((text[end] & 0xc0) == 0x80) --end;\n        text.resize(end);')
    edit(va/'voice_assistant.h','  bool is_running() const { return this->state_ != State::IDLE; }',
         '  size_t reply_frames() const { return stream_ended_ ? speaker_bytes_received_ / 2 : 0; }\n  bool is_running() const { return this->state_ != State::IDLE; }')
    # request_stop() otherwise waits indefinitely for a missing HA RUN_END after STT.
    edit(va/'voice_assistant.cpp','    case State::AWAITING_RESPONSE:\n      this->signal_stop_();\n      break;',
         '    case State::AWAITING_RESPONSE:\n      this->signal_stop_();\n      this->set_state_(State::IDLE, State::IDLE);\n      break;')
    # In this ESPHome version cancel_response_ handles media players only.
    # Do not strand the next request when leaving a stalled speaker stream.
    edit(va/'voice_assistant.cpp','void VoiceAssistant::cancel_response_() {',
         """void VoiceAssistant::cancel_response_() {
  if (this->speaker_ != nullptr) {
    this->signal_stop_();
    this->set_state_after_mic_stop_(State::RESPONSE_FINISHED);
  }""")
    # A cancelled API stream can still deliver PCM and STREAM_END while idle or
    # while the next microphone is open. Do not let them finish the next reply.
    stream_header=(root/'apps/app_launcher/assist_stream.h').read_text(encoding='utf8')
    target=va/'assist_stream.h'
    if not target.exists() or target.read_text(encoding='utf8')!=stream_header:
        target.write_text(stream_header,encoding='utf8')
    vh=va/'voice_assistant.h'; vc=va/'voice_assistant.cpp'
    edit(vh,'#pragma once','#pragma once\n#include "assist_stream.h"')
    edit(vh,'  bool wait_for_stream_end_{false};','  ::watchha::AssistStream watch_stream_;\n  bool wait_for_stream_end_{false};')
    edit(vc,'  State old_state = this->state_;',r"""  State old_state = this->state_;
  if (state == State::START_MICROPHONE || state == State::IDLE) {
    this->watch_stream_.reset();
    this->wait_for_stream_end_ = false;
    this->stream_ended_ = false;
    this->cancel_timeout(SPEAKER_IDLE_TIMEOUT_ID);
    this->cancel_timeout(PLAYBACK_TIMEOUT_ID);
    this->speaker_buffer_size_ = this->speaker_buffer_index_ = this->speaker_bytes_received_ = 0;
  }""")
    edit(vc,'void VoiceAssistant::request_stop() {',r"""void VoiceAssistant::request_stop() {
  this->watch_stream_.reset();
  this->stream_ended_ = this->wait_for_stream_end_ = false;
  this->speaker_buffer_size_ = this->speaker_buffer_index_ = this->speaker_bytes_received_ = 0;
  this->cancel_timeout(SPEAKER_IDLE_TIMEOUT_ID);
  this->cancel_timeout(PLAYBACK_TIMEOUT_ID);""")
    edit(vc,'        this->wait_for_stream_end_ = true;',r"""        if (!this->watch_stream_.start(this->state_ == State::STREAMING_RESPONSE ||
              this->state_ == State::AWAITING_RESPONSE || this->desired_state_ == State::STREAMING_RESPONSE ||
              this->desired_state_ == State::AWAITING_RESPONSE)) {
          break;
        }
        this->stream_ended_ = false;
        this->wait_for_stream_end_ = true;""")
    edit(vc,'        this->stream_ended_ = true;',r"""        if (!this->watch_stream_.finish()) {
          break;
        }
        this->stream_ended_ = true;""")
    edit(vc,'void VoiceAssistant::on_audio(const api::VoiceAssistantAudio &msg) {',r"""void VoiceAssistant::on_audio(const api::VoiceAssistantAudio &msg) {
  if (!this->watch_stream_.accepting()) return;
  if (this->speaker_bytes_received_ == 0 && msg.data_len) printf("[HA Bot] TTS FIRST PCM\n");""")
    edit(vc,'        this->clear_buffers_();\n\n        this->wait_for_stream_end_ = false;',r"""        this->continue_conversation_ = this->watch_stream_.followUp(
            this->continue_conversation_, this->speaker_bytes_received_);
        this->watch_stream_.reset();
        this->clear_buffers_();

        this->wait_for_stream_end_ = false;""")
    # Forced exit is a terminal event, not a pause. Stop the HA transport once,
    # bypass the normal playback-drain path, and suppress late turn callbacks.
    edit(vh,'  size_t reply_frames() const {',r"""  void watch_force_end();
  size_t reply_frames() const {""")
    edit(vc,'void VoiceAssistant::request_start(bool continuous, bool silence_detection) {',r"""void VoiceAssistant::watch_force_end() {
  if (this->watch_stream_.aborted) return;
  const bool notify = this->watch_stream_.abort();
  const State previous = this->state_;
  this->continuous_ = this->continue_conversation_ = false;
  this->cancel_timeout(SPEAKER_IDLE_TIMEOUT_ID);
  this->cancel_timeout(PLAYBACK_TIMEOUT_ID);
  this->end_run_();
  this->conversation_id_.clear();
  this->end_pending_ = false;  // UI already closed, no deferred on_end for the next turn
  this->wait_for_stream_end_ = this->stream_ended_ = false;
  this->speaker_buffer_size_ = this->speaker_buffer_index_ = this->speaker_bytes_received_ = 0;
  if (this->speaker_ != nullptr) this->speaker_->stop();
  if (this->api_client_ != nullptr && previous != State::IDLE) this->signal_stop_();
  if (previous == State::START_MICROPHONE || previous == State::STARTING_MICROPHONE ||
      previous == State::START_PIPELINE || previous == State::STARTING_PIPELINE ||
      previous == State::STREAMING_MICROPHONE || previous == State::STOP_MICROPHONE ||
      previous == State::STOPPING_MICROPHONE) {
    this->set_state_(State::STOP_MICROPHONE, State::IDLE);
  } else {
    this->set_state_(State::IDLE, State::IDLE);
  }
  if (notify) this->tts_stream_end_trigger_.trigger();
}

void VoiceAssistant::request_start(bool continuous, bool silence_detection) {""")
    edit(vc,'switch (msg.event_type) {\n    case api::enums::VOICE_ASSISTANT_RUN_START:',r"""if (this->watch_stream_.aborted) {
    if (msg.event_type != api::enums::VOICE_ASSISTANT_RUN_START ||
        (this->state_ != State::STARTING_PIPELINE && this->state_ != State::STREAMING_MICROPHONE)) return;
    this->watch_stream_.newRun();
  }
  switch (msg.event_type) {
    case api::enums::VOICE_ASSISTANT_RUN_START:""")
    # The factory HAL owns provisioning and STA. Do not create a second Wi-Fi driver.
    edit(parts/'network/util.h','namespace esphome::network {','namespace esphome::network {\nbool watch_sta_connected();')
    edit(parts/'network/util.h','  return false;\n  // NOLINTEND','  return watch_sta_connected();\n  // NOLINTEND')
    edit(parts/'network/util.cpp','IPAddresses get_ip_addresses() {','IPAddresses watch_sta_addresses();\nIPAddresses get_ip_addresses() {\n  return watch_sta_addresses();')
    edit(parts/'mdns/mdns_component.cpp','#if defined(USE_WIFI) || defined(USE_ETHERNET) || defined(USE_OPENTHREAD)','#if defined(USE_ESP32)')
    edit(parts/'mdns/mdns_component.cpp','#elif defined(USE_WIFI)\n    MDNS_STATIC_CONST_CHAR(NETWORK_WIFI', '#elif defined(USE_ESP32)\n    MDNS_STATIC_CONST_CHAR(NETWORK_WIFI')
    # Provide the native dynamic subscription primitive for HA text inputs, without a separate wizard.
    wizard=(package/'components/api/api_wizard.cpp').read_text(encoding='utf8')
    fn=wizard.split('void APIConnection::resend_state_subscriptions',1)[1].split('#endif',1)[0]
    (src/'linked_inputs.cpp').write_text('#include "esphome/components/api/api_server.h"\nnamespace esphome::api {\nvoid APIConnection::resend_state_subscriptions'+fn+'}\n',encoding='utf8')
    # Rename ESPHome entry point only; retain its own task, setup, preferences, scheduler and loop.
    edit(parts/'esp32/core.cpp','void app_main()', 'void start_esphome()')

    for file in src.rglob('*'):
        if file.is_file():
            esp32.add_extra_build_file('src/' + file.relative_to(src).as_posix(), file)
