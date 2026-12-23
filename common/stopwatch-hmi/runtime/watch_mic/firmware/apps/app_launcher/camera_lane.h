// SPDX-License-Identifier: MIT
#pragma once
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace watchha::preview {
struct JpegJob {
    const uint8_t* bytes;
    int size;
    int64_t networkUs;
};

// One producer, one decoder. The producer fills the OTHER buffer during
// decode, then collects the result before reusing the decoder's buffer.
// All state changes are made under the lock, never HTTP, decode or display.
template<class Decode> class DecodeLane {
    enum class State { Idle, Working, Done, Stop, Stopped };
    std::mutex lock;
    std::condition_variable changed;
    State state=State::Idle;
    JpegJob job{};
    bool success=false;
    Decode& decode;
public:
    explicit DecodeLane(Decode& fn):decode(fn){}
    void run(){
        std::unique_lock guard(lock);
        for(;;){
            changed.wait(guard,[&]{return state==State::Working || state==State::Stop;});
            if(state==State::Stop)break;
            const auto data=job;
            guard.unlock();
            const bool ok=decode(data);
            guard.lock();
            success=ok;state=State::Done;changed.notify_one();
        }
        // Wake the owner under the lock: once it acquires the lock again,
        // this worker will never access the lane or either buffer again.
        state=State::Stopped;changed.notify_one();
    }
    void submit(JpegJob data){
        std::lock_guard guard(lock);
        assert(state==State::Idle);
        job=data;state=State::Working;changed.notify_one();
    }
    // Nonblocking before HTTP; blocking after HTTP to enforce backpressure.
    bool collect(bool wait,bool& ok){
        std::unique_lock guard(lock);
        if(wait)changed.wait(guard,[&]{return state!=State::Working;});
        if(state!=State::Done)return false;
        ok=success;state=State::Idle;return true;
    }
    void close(){
        std::unique_lock guard(lock);
        changed.wait(guard,[&]{return state!=State::Working;});
        state=State::Stop;changed.notify_one();
        changed.wait(guard,[&]{return state==State::Stopped;});
    }
};
}
