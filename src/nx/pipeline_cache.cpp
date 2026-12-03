#include "pipeline_cache.hpp"
namespace hp2::nx {
#if !defined(__SWITCH2__) && !defined(HP2_ENABLE_DEKO3D)
#include "pipeline_cache_seed.inc"
#endif
PipelineCacheSeed BundledPipelineCache() noexcept
{
#if defined(__SWITCH2__) || defined(HP2_ENABLE_DEKO3D)
    // The bundled Maxwell cache belongs to Switch 1, not Ampere/VI2.
    return {};
#else
    return {embeddedPipelineCache,sizeof(embeddedPipelineCache)};
#endif
}
}
