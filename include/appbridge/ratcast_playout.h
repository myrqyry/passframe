#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>

namespace appbridge::ratcast {
// Caller owns synchronization. Each producer stream supplies monotonic
// timestamps; independent caps prevent one stream consuming all storage.
template<class T> class Timeline {
    std::deque<T> video_,audio_;
    size_t vcap_,acap_,vpeak_=0,apeak_=0;
    bool video_first() const {
        return !video_.empty()&&(audio_.empty()||video_.front().stamp<=audio_.front().stamp);
    }
public:
    Timeline(size_t video_cap,size_t audio_cap):vcap_(video_cap),acap_(audio_cap){}
    bool empty() const {return video_.empty()&&audio_.empty();}
    bool full(bool video) const {return video?video_.size()>=vcap_:audio_.size()>=acap_;}
    bool push(bool video,T&& value){
        if(full(video))return false;
        auto& q=video?video_:audio_;
        q.push_back(std::move(value));
        auto& peak=video?vpeak_:apeak_;
        peak=std::max(peak,q.size());
        return true;
    }
    const T* next() const {
        if(empty())return nullptr;
        return video_first()?&video_.front():&audio_.front();
    }
    // Precondition: !empty().
    T take(){
        auto& q=video_first()?video_:audio_;
        T result=std::move(q.front());q.pop_front();return result;
    }
    size_t size(bool video) const {return video?video_.size():audio_.size();}
    size_t peak(bool video) const {return video?vpeak_:apeak_;}
};
}
