#pragma once
#include "rme/math/Vec.hpp"
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <vector>
namespace rme::runtime {
using ObjectId=uint64_t;
struct ObjectState {ObjectId id=0;Vec3 position{};float yaw=0;};
struct Behaviour {
    std::function<void(ObjectId)> start,stop;
    std::function<void(ObjectId,float)> fixedUpdate;
};
// Uses the project's persistent object IDs. Mutation is deferred during ticks.
class World {
    struct Entry {ObjectState state;Behaviour behaviour;bool started=false;};
    std::map<ObjectId,Entry> objects_;
    std::vector<std::function<void()>> pending_;
    bool updating_=false;
    void flush();
public:
    ~World();
    World()=default;
    World(const World&)=delete;
    World& operator=(const World&)=delete;
    void synchronize(std::span<const ObjectState>);
    void attach(ObjectId,Behaviour);
    void remove(ObjectId);
    void clear();
    void fixedUpdate(float dt);
    bool contains(ObjectId id)const{return objects_.contains(id);}
    size_t size()const{return objects_.size();}
    const ObjectState& object(ObjectId id)const{return objects_.at(id).state;}
};
}
