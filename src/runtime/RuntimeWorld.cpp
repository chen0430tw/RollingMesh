#include "rme/runtime/RuntimeWorld.hpp"
#include <cmath>
#include <set>
#include <stdexcept>
namespace rme::runtime {
World::~World(){try{clear();}catch(...){}}
void World::flush(){auto commands=std::move(pending_);pending_.clear();for(auto&f:commands)f();}
void World::synchronize(std::span<const ObjectState> states){
    if(updating_)throw std::logic_error("synchronize outside fixed update");
    std::set<ObjectId> ids;
    for(auto&s:states)if(!s.id||!ids.insert(s.id).second||!std::isfinite(s.position.x)||!std::isfinite(s.position.y)||!std::isfinite(s.position.z)||!std::isfinite(s.yaw))throw std::invalid_argument("invalid runtime object");
    std::vector<ObjectId> removed;for(auto&[id,_]:objects_)if(!ids.contains(id))removed.push_back(id);
    for(auto id:removed)remove(id);
    for(auto&s:states){auto [i,inserted]=objects_.try_emplace(s.id);i->second.state=s;}
}
void World::attach(ObjectId id,Behaviour behaviour){
    if(updating_){pending_.push_back([this,id,b=std::move(behaviour)]()mutable{attach(id,std::move(b));});return;}
    auto&i=objects_.at(id);if(i.started&&i.behaviour.stop)i.behaviour.stop(id);
    i.behaviour=std::move(behaviour);i.started=false;
}
void World::remove(ObjectId id){
    if(updating_){pending_.push_back([this,id]{remove(id);});return;}
    auto i=objects_.find(id);if(i==objects_.end())return;
    auto entry=std::move(i->second);objects_.erase(i);
    if(entry.started&&entry.behaviour.stop)entry.behaviour.stop(id);
}
void World::clear(){
    if(updating_){pending_.push_back([this]{clear();});return;}
    while(!objects_.empty())remove(objects_.begin()->first);
    pending_.clear();
}
void World::fixedUpdate(float dt){
    if(!std::isfinite(dt)||dt<0)throw std::invalid_argument("invalid runtime timestep");
    if(dt==0)return;
    if(updating_)throw std::logic_error("recursive runtime update");
    updating_=true;
    try{for(auto&[id,e]:objects_){if(!e.started){e.started=true;if(e.behaviour.start)e.behaviour.start(id);}if(e.behaviour.fixedUpdate)e.behaviour.fixedUpdate(id,dt);}}
    catch(...){updating_=false;flush();throw;}
    updating_=false;flush();
}
}
