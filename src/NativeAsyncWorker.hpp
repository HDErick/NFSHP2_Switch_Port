#pragma once

#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#ifdef __SWITCH__
#include <pthread.h>
#endif

namespace hp2 {
// Jobs own their inputs and results. No decoder runs under this queue's lock,
// and polling a future never waits for I/O. Closing cancels unstarted jobs and
// joins the active job before any owning device can be destroyed.
class NativeAsyncWorker final {
public:
    explicit NativeAsyncWorker(void (*configure)()=nullptr)
        :configure_(configure) {
#ifdef __SWITCH__
        // NativeJukeboxStream's bounded tail probe alone uses 64 KiB.
        // Do not depend on the SDK's small default pthread stack.
        pthread_attr_t attributes;
        int error=pthread_attr_init(&attributes);
        if(error)throw std::runtime_error("Cannot initialize decode thread attributes");
        error=pthread_attr_setstacksize(&attributes,512*1024);
        if(!error)error=pthread_create(&thread_,&attributes,[](void* owner) -> void* {
            auto& self=*static_cast<NativeAsyncWorker*>(owner);
            if(self.configure_)self.configure_();
            self.Run();return nullptr;
        },this);
        pthread_attr_destroy(&attributes);
        if(error)throw std::runtime_error("Cannot start decode worker");
        started_=true;
#else
        thread_=std::thread([this] {if(configure_)configure_();Run();});
#endif
    }
    ~NativeAsyncWorker() {Stop();}
    NativeAsyncWorker(const NativeAsyncWorker&)=delete;
    NativeAsyncWorker& operator=(const NativeAsyncWorker&)=delete;

    template<class Task>
    auto Submit(Task&& function) -> std::future<std::invoke_result_t<Task>> {
        using Result=std::invoke_result_t<Task>;
        std::packaged_task<Result()> task(std::forward<Task>(function));
        auto result=task.get_future();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(stopping_)throw std::runtime_error("Decode worker is closed");
            jobs_.emplace_back([task=std::move(task)]() mutable {task();});
        }
        wake_.notify_one();
        return result;
    }

    void Stop() noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_=true;jobs_.clear();
        }
        wake_.notify_one();
#ifdef __SWITCH__
        if(started_) {pthread_join(thread_,nullptr);started_=false;}
#else
        if(thread_.joinable())thread_.join();
#endif
    }

private:
    void Run() {
        for(;;) {
            std::packaged_task<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock,[this] {return stopping_ || !jobs_.empty();});
                if(stopping_)return;
                job=std::move(jobs_.front());jobs_.pop_front();
            }
            job();
        }
    }
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::packaged_task<void()>> jobs_;
    bool stopping_{};
    void (*configure_)(){};
#ifdef __SWITCH__
    pthread_t thread_{};
    bool started_{};
#else
    std::thread thread_;
#endif
};
}
