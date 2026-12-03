#include "src/NativeAsyncWorker.hpp"
#include <atomic>
#include <cassert>
#include <memory>

int main()
{
    hp2::NativeAsyncWorker worker;
    const auto caller=std::this_thread::get_id();
    auto owned=worker.Submit([data=std::make_unique<int>(37),caller] {
        assert(std::this_thread::get_id()!=caller);return *data;
    });
    assert(owned.get()==37);
    auto failure=worker.Submit([]() -> int {throw std::runtime_error("decode failed");});
    bool caught=false;
    try {(void)failure.get();}catch(const std::runtime_error&) {caught=true;}
    assert(caught);

    std::promise<void> entered,release;
    auto gate=release.get_future();
    auto active=worker.Submit([&entered,gate=std::move(gate)]() mutable {
        entered.set_value();gate.get();return 19;
    });
    entered.get_future().get();
    assert(active.wait_for(std::chrono::seconds(0))==std::future_status::timeout);
    std::atomic<unsigned> unwanted{0};
    auto queued=worker.Submit([&] {++unwanted;});
    std::thread stop([&] {worker.Stop();});
    // Stop cancels queued work before waiting for the active decoder.
    queued.wait();
    release.set_value();stop.join();
    assert(active.get()==19 && unwanted==0);
#ifndef HP2_DISABLE_DIAGNOSTICS
    const auto statistics=worker.TakeStatistics();
    assert(statistics.jobs==3 && statistics.queuedPeak>=1 && statistics.peakWorkNanoseconds>0);
    assert(worker.TakeStatistics().jobs==0);
#endif
    bool cancelled=false;
    try {queued.get();}catch(const std::future_error&) {cancelled=true;}
    assert(cancelled);
    bool closed=false;
    try {(void)worker.Submit([] {});}catch(const std::runtime_error&) {closed=true;}
    assert(closed);
}
