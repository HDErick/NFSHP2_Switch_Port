#include "indep/inc/VoronoiClip.hpp"
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <vector>

extern int collisionWitnessTransformCache,collisionWitnessMemo,collisionMemoGate;
extern std::atomic<std::uint64_t> collisionMemoHits,collisionMemoVerified,collisionMemoMismatches;
extern std::atomic<std::uint64_t> collisionMemoGateFlips;
void collisionWitnessMemoRelease();
void collisionHelperRun(unsigned,void (*)(void*,unsigned),void*);
int32_t collisionWitnessQueryDetached(CollisionWitness*,const float*,const float*,const float*,const float*,
    std::uint32_t*,std::uint64_t*);

struct Case {
    std::array<float,16> first{},second{};
    std::array<float,4> a{},b{};
    CollisionWitness start{},expected{};
    std::uint32_t seed{},after{};
    int result{};
};
bool same(const CollisionWitness& a,const CollisionWitness& b)
{
    return a.side==b.side && a.first==b.first && a.second==b.second &&
        std::memcmp(a.firstPoint,b.firstPoint,12)==0 && std::memcmp(a.secondPoint,b.secondPoint,12)==0 &&
        std::memcmp(&a.distance,&b.distance,sizeof(float))==0;
}
void check(void* data,unsigned index)
{
    auto& item=(*static_cast<std::vector<Case>*>(data))[index];
    auto actual=item.start;auto seed=item.seed;
    std::uint64_t counters[4]{};
    const auto result=collisionWitnessQueryDetached(&actual,item.first.data(),item.a.data(),
        item.second.data(),item.b.data(),&seed,counters);
    assert(result==item.result && seed==item.after && same(actual,item.expected));
}
int main()
{
    CollisionBox first{},second{};
    const float high[3]={1.25f,2.0f,0.75f},low[3]={-1.25f,-2.0f,-0.75f};
    collisionBoxInitialize(&first,high,low);collisionBoxInitialize(&second,high,low);
    std::vector<Case> cases(4096);
    collisionWitnessMemo=0;collisionWitnessTransformCache=0;
    for(std::size_t index=0;index<cases.size();++index) {
        auto& item=cases[index];
        item.first[0]=item.first[5]=item.first[10]=item.first[15]=1;
        const float angle=static_cast<float>(index%257)*0.02454369f;
        item.second[0]=item.second[5]=std::cos(angle);
        item.second[1]=std::sin(angle);item.second[4]=-item.second[1];
        item.second[10]=item.second[15]=1;
        item.a={{0,0,0,1}};
        item.b={{static_cast<float>(index%29)*0.31f-4.3f,
            static_cast<float>((index/29)%19)*0.43f-3.7f,static_cast<float>(index%7)*0.29f-0.8f,1}};
        collisionWitnessInitialize(&item.start,&first.geometry,&second.geometry);
        item.start.first=&first.geometry.vertices[index%8];
        item.start.second=&second.geometry.vertices[(index/8)%8];
        item.seed=0x19374321u+static_cast<std::uint32_t>(index);
        item.expected=item.start;item.after=item.seed;
        item.result=collisionWitnessQuery(&item.expected,item.first.data(),item.a.data(),
            item.second.data(),item.b.data(),&item.after);
    }
    collisionWitnessTransformCache=1;
    // Parallel detached results must retain the serial RNG and witness state.
    collisionHelperRun(static_cast<unsigned>(cases.size()),check,&cases);
    collisionWitnessMemo=2;collisionMemoGate=0;
    for(unsigned repeat=0;repeat<6;++repeat)
        collisionHelperRun(static_cast<unsigned>(cases.size()),check,&cases);
    assert(collisionMemoHits.load()>0 && collisionMemoVerified.load()>0 && collisionMemoMismatches.load()==0);
    // Rebuilding different geometry at the same address must invalidate keys.
    const auto before=first.geometry.generation;
    const float larger[3]={2.25f,3.0f,1.75f};
    collisionBoxInitialize(&first,larger,low);
    assert(first.geometry.generation!=before);
    collisionWitnessMemo=0;collisionWitnessTransformCache=0;
    for(auto& item:cases) {
        item.expected=item.start;item.after=item.seed;
        item.result=collisionWitnessQuery(&item.expected,item.first.data(),item.a.data(),
            item.second.data(),item.b.data(),&item.after);
    }
    collisionWitnessTransformCache=1;collisionWitnessMemo=2;
    collisionHelperRun(static_cast<unsigned>(cases.size()),check,&cases);
    // A cold, low-reuse workload must also remain exact as the memo gate closes.
    collisionWitnessMemoRelease();collisionMemoGate=1;
    collisionHelperRun(static_cast<unsigned>(cases.size()),check,&cases);
    assert(collisionMemoGateFlips.load()>0);
    std::printf("36864 parallel collision queries matched serial; %llu verified memo hits, zero mismatches\n",
        static_cast<unsigned long long>(collisionMemoVerified.load()));
    collisionWitnessMemoRelease();
}
