#pragma once
#include "media_preview_decode.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace openxmb::menu_preview {
enum class State { idle, queued, ready, failed };
struct Request {
    std::filesystem::path path;
    std::string key; // identifies the decoded image for a cache; may be empty
    Kind kind;
    std::atomic<State> state{State::idle};
    photos::Bitmap image;
};

// One CPU decoder per open folder; only visible entries enqueue work. Weak
// requests discard closed entries without retaining their textures or menus.
// The worker owns the queue's state with it, so closing a folder stops the
// queue at once: a decode under way finishes on the worker, which then exits,
// instead of holding up the menu (videos and large photos take ~0.5 s).
class Queue {
public:
    using Decoder = std::function<photos::Bitmap(const std::filesystem::path&,Kind,int)>;
    // Called on the worker with each image it decodes, whether or not the row
    // that asked for it is still shown, so a cache keeps work already done.
    using Decoded = std::function<void(const Request&)>;
    explicit Queue(Decoder decoder=decode, std::size_t capacity=24, Decoded decoded={})
        : shared_(std::make_shared<Shared>(std::move(decoder),capacity,std::move(decoded))) {
        std::thread([shared=shared_]{run(*shared);}).detach();
    }
    ~Queue() {
        { std::lock_guard lock(shared_->mutex); shared_->stopping=true; shared_->pending.clear(); }
        shared_->changed.notify_all();
    }
    Queue(const Queue&)=delete;
    Queue& operator=(const Queue&)=delete;
    // Drops requests not yet started (the folder was left); the one being
    // decoded finishes.
    void cancel_pending() {
        std::lock_guard lock(shared_->mutex);
        for(const auto& weak:shared_->pending)
            if(const auto request=weak.lock()) {auto queued=State::queued;request->state.compare_exchange_strong(queued,State::idle);}
        shared_->pending.clear();
    }
    bool enqueue(const std::shared_ptr<Request>& request) {
        auto& self=*shared_;
        std::lock_guard lock(self.mutex);
        std::erase_if(self.pending,[](const auto& weak){return weak.expired();});
        if(self.stopping || self.pending.size()>=self.capacity) return false;
        auto expected=State::idle;
        if(!request->state.compare_exchange_strong(expected,State::queued)) return false;
        self.pending.push_back(request); self.changed.notify_one(); return true;
    }
private:
    struct Shared {
        Shared(Decoder d,std::size_t c,Decoded done):decoder(std::move(d)),capacity(c),decoded(std::move(done)) {}
        Decoder decoder;
        Decoded decoded;
        std::size_t capacity;
        std::mutex mutex;
        std::condition_variable changed;
        std::deque<std::weak_ptr<Request>> pending;
        bool stopping{};
    };
    static void run(Shared& self) {
        for(;;) {
            std::shared_ptr<Request> request;
            {
                std::unique_lock lock(self.mutex);
                self.changed.wait(lock,[&self]{return self.stopping || !self.pending.empty();});
                if(self.stopping) return;
                request=self.pending.front().lock();self.pending.pop_front();
            }
            if(!request) continue;
            try {
                request->image=self.decoder(request->path,request->kind,256);
                const auto& image=request->image;
                const bool valid=image.width>0 && image.height>0 && image.width<=256 && image.height<=256 &&
                    image.rgba.size()==static_cast<std::size_t>(image.width)*image.height*4;
                if(valid&&self.decoded) try {self.decoded(*request);} catch(...) {}
                request->state.store(valid?State::ready:State::failed,std::memory_order_release);
            } catch(...) {request->state.store(State::failed,std::memory_order_release);}
        }
    }
    std::shared_ptr<Shared> shared_;
};
}
