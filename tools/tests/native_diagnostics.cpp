#include "src/nx/performance_log.hpp"
#include <cassert>
#include <limits>
#include <sstream>

int main() {
    using namespace hp2;
    NativePerformanceHistogram histogram;
    assert(histogram.Quantile(.95)==0 && histogram.Mean()==0);
    for(int i=0;i<100;++i)histogram.Observe(i<90 ? 8.0:12.0,1000.0/120.0);
    assert(histogram.count==100 && histogram.overBudget==10);
    assert(histogram.Quantile(.5)>=8.0 && histogram.Quantile(.5)<=8.125);
    assert(histogram.Quantile(.95)>=12.0 && histogram.Quantile(.95)<=12.125);
    histogram.Observe(std::numeric_limits<double>::quiet_NaN(),8);histogram.Observe(-1,8);
    assert(histogram.count==100);
    histogram.Observe(100,8);assert(histogram.Quantile(1)==100);
    assert(std::abs(nativeDiagnosticBudget(0)-1000.0/120.0)<1.e-6);

    std::ostringstream log;
    nx::userSettings.frameLimit=120;nx::gameplayPresentation=true;
    nx::NativePerformanceJournal journal(log);
    EcstasyVulkanFrameStatistics frame;
    frame.presentAccepted=frame.gpuTimeAvailable=true;
    auto& d=frame.nativeDiagnostics;d.enabled=d.cpuSample=d.gpuDetailAvailable=true;
    const auto reflection=static_cast<std::size_t>(NativeRenderCategory::Reflections);
    d.draws[reflection]=1;d.gpuCategoryMs[reflection]=1.25;
    frame.submittedFrame=100;frame.completedGpuFrame=d.completedDetailFrame=99;journal.Observe(frame);
    frame.submittedFrame=101;frame.completedGpuFrame=d.completedDetailFrame=100;journal.Observe(frame);
    frame.submittedFrame=102;frame.completedGpuFrame=101;journal.Observe(frame);
    journal.Flush();
    auto output=log.str();
    assert(output.find("detail_samples=1")!=output.npos);
    assert(output.find("name=reflections draws=1.000")!=output.npos);
    assert(output.find("gpu_ms=1.250")!=output.npos);
    assert(output.find("over_budget_5pct=")!=output.npos);
    assert(output.find("native.quality cap=120")!=output.npos);
    // A quality transition cannot reuse the preceding mode's GPU sample.
    nx::userSettings.frameLimit=0;
    frame.submittedFrame=103;frame.completedGpuFrame=d.completedDetailFrame=102;journal.Observe(frame);
    journal.Flush();output=log.str();
    const auto second=output.rfind("native.gpu");
    assert(output.substr(second).find("detail_samples=0")!=output.npos);
}
