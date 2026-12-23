#pragma once
#include "rme/math/Vec.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
namespace rme::physics {
using BodyId=uint64_t;
struct BodyDesc {
    BodyId id=0;
    Vec3 position{},halfExtent{.5f,.5f,.5f},velocity{};
    float mass=0,friction=.6f,restitution=0;
    bool trigger=false;
    uint16_t group=1,mask=0xffff;
};
struct CharacterDesc {
    BodyId id=0;Vec3 feet{};float radius=.35f,height=1.f,stepHeight=.25f,maxSlope=.785398f;
    uint16_t group=2,mask=0xffff;
};
struct Hit {BodyId id=0;Vec3 position{},normal{};float fraction=0;};
class World {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    explicit World(Vec3 gravity={0,-9.81f,0});
    ~World();
    World(const World&)=delete;World&operator=(const World&)=delete;
    void addBox(const BodyDesc&);
    void addCharacter(const CharacterDesc&);
    void remove(BodyId);
    void clear();
    void step(float seconds);
    void moveCharacter(BodyId,Vec3 displacement);
    // Only from the ground, unless `airborne` (the caller allows a moment after running off an edge).
    void jump(BodyId,float speed=4.5f,bool airborne=false);
    bool grounded(BodyId)const;
    Vec3 position(BodyId)const;
    void position(BodyId,Vec3);
    Vec3 velocity(BodyId)const;
    void velocity(BodyId,Vec3);
    std::optional<Hit> raycast(Vec3 from,Vec3 to,uint16_t mask=0xffff)const;
    std::vector<BodyId> overlaps(BodyId trigger)const;
    std::vector<BodyDesc> snapshot()const;
};
}
