#include "indep/inc/Ecstasy.hpp"
#include "indep/inc/Texture.hpp"
#include <cassert>

int main()
{
    using namespace hp2;
    EditorMarkerSolidGeometry::Strip first,otherMaterial,otherLod;
    otherMaterial.lightMaterialIndex=first.lightMaterialIndex+1;
    otherLod.autoK=first.autoK+1;
    TextureInfo a,b;
    OpaqueSceneryBatch batch;
    batch.Append({&first,&a,0});batch.Append({&first,&a,0});
    batch.Append({&otherMaterial,&a,0});batch.Append({&otherLod,&a,0});
    batch.Append({&first,&b,0});batch.Append({&first,&b,4});
    assert(batch.runs.size()==5 && batch.runs[0].count==2);
    std::size_t ordinal=0;
    for(const auto& run:batch.runs) {
        assert(run.first==ordinal);
        for(std::size_t at=0;at<run.count;++at,++ordinal)
            assert(batch.runStrips[run.first+at]==batch.strips[ordinal].geometry);
    }
    assert(ordinal==batch.strips.size());
    // Splitting a maximal run must neither wrap its packet count nor lose a strip.
    OpaqueSceneryBatch large;
    for(unsigned at=0;at<65537;++at)large.Append({&first,&a,0});
    assert(large.runs.size()==2 && large.runs[0].count==65535 &&
        large.runs[1].first==65535 && large.runs[1].count==2);
}
