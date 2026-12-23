#include "rme/physics/PhysicsWorld.hpp"
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionDispatch/btGhostObject.h>
#include <BulletDynamics/Character/btKinematicCharacterController.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
namespace rme::physics {
namespace {
btVector3 v(Vec3 p){return {p.x,p.y,p.z};}Vec3 v(const btVector3&p){return {p.x(),p.y(),p.z()};}
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
}
struct World::Impl {
    struct Entry {
        BodyDesc desc;float footOffset=0,maxSlope=.785398f;
        std::unique_ptr<btCollisionShape> shape;
        std::unique_ptr<btDefaultMotionState> motion;
        std::unique_ptr<btCollisionObject> object;
        std::unique_ptr<btKinematicCharacterController> controller;
    };
    btDefaultCollisionConfiguration config;
    btCollisionDispatcher dispatcher{&config};
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btGhostPairCallback ghosts;
    btDiscreteDynamicsWorld world{&dispatcher,&broadphase,&solver,&config};
    std::map<BodyId,Entry> entries;
    Impl(Vec3 gravity){world.setGravity(v(gravity));broadphase.getOverlappingPairCache()->setInternalGhostPairCallback(&ghosts);}
    BodyId id(const btCollisionObject* object)const{for(auto&[id,e]:entries)if(e.object.get()==object)return id;return 0;}
};
World::World(Vec3 gravity):impl_(std::make_unique<Impl>(gravity)){if(!finite(gravity))throw std::invalid_argument("invalid gravity");}
World::~World(){clear();}
void World::addBox(const BodyDesc&d){
    if(!d.id||impl_->entries.contains(d.id)||!finite(d.position)||!finite(d.halfExtent)||!finite(d.velocity)||d.halfExtent.x<=0||d.halfExtent.y<=0||d.halfExtent.z<=0||!std::isfinite(d.mass)||d.mass<0||!std::isfinite(d.friction)||d.friction<0||!std::isfinite(d.restitution)||d.restitution<0||d.restitution>1||!d.group||(d.trigger&&d.mass!=0))throw std::invalid_argument("invalid physics body");
    Impl::Entry e;e.desc=d;e.shape=std::make_unique<btBoxShape>(v(d.halfExtent));
    btTransform t;t.setIdentity();t.setOrigin(v(d.position));
    if(d.trigger){auto object=std::make_unique<btPairCachingGhostObject>();object->setWorldTransform(t);object->setCollisionShape(e.shape.get());object->setCollisionFlags(btCollisionObject::CF_NO_CONTACT_RESPONSE);e.object=std::move(object);impl_->world.addCollisionObject(e.object.get(),d.group,d.mask);}
    else {e.motion=std::make_unique<btDefaultMotionState>(t);btVector3 inertia{0,0,0};if(d.mass>0)e.shape->calculateLocalInertia(d.mass,inertia);btRigidBody::btRigidBodyConstructionInfo info(d.mass,e.motion.get(),e.shape.get(),inertia);info.m_friction=d.friction;info.m_restitution=d.restitution;auto body=std::make_unique<btRigidBody>(info);body->setLinearVelocity(v(d.velocity));impl_->world.addRigidBody(body.get(),d.group,d.mask);e.object=std::move(body);}
    impl_->entries.emplace(d.id,std::move(e));
}
void World::addCharacter(const CharacterDesc&d){
    if(!d.id||impl_->entries.contains(d.id)||!finite(d.feet)||!std::isfinite(d.radius)||d.radius<=0||!std::isfinite(d.height)||d.height<=0||!std::isfinite(d.stepHeight)||d.stepHeight<0||!std::isfinite(d.maxSlope)||d.maxSlope<0||d.maxSlope>=1.570796f||!d.group)throw std::invalid_argument("invalid character");
    Impl::Entry e;e.desc.id=d.id;e.desc.group=d.group;e.desc.mask=d.mask;e.footOffset=d.height*.5f+d.radius;e.maxSlope=d.maxSlope;
    // This Bullet controller starts Z-up and rotates the ghost when setUp(Y)
    // runs in its constructor. Start with a Z capsule so the result is upright.
    e.shape=std::make_unique<btCapsuleShapeZ>(d.radius,d.height);auto ghost=std::make_unique<btPairCachingGhostObject>();btTransform t;t.setIdentity();t.setOrigin(v(d.feet+Vec3{0,e.footOffset,0}));ghost->setWorldTransform(t);ghost->setCollisionShape(e.shape.get());ghost->setCollisionFlags(btCollisionObject::CF_CHARACTER_OBJECT);
    e.controller=std::make_unique<btKinematicCharacterController>(ghost.get(),static_cast<btConvexShape*>(e.shape.get()),d.stepHeight,btVector3{0,1,0});e.controller->setGravity(impl_->world.getGravity());e.controller->setMaxSlope(d.maxSlope);
    // A ghost-only sweep sees the current overlap cache and can miss a distant
    // wall during a large movement. Query the world's swept broadphase instead.
    e.controller->setUseGhostSweepTest(false);e.controller->setMaxPenetrationDepth(.01f);e.object=std::move(ghost);
    impl_->world.addCollisionObject(e.object.get(),d.group,d.mask);impl_->world.addAction(e.controller.get());impl_->entries.emplace(d.id,std::move(e));
}
void World::remove(BodyId id){auto i=impl_->entries.find(id);if(i==impl_->entries.end())return;auto&e=i->second;if(e.controller)impl_->world.removeAction(e.controller.get());if(auto b=btRigidBody::upcast(e.object.get()))impl_->world.removeRigidBody(b);else impl_->world.removeCollisionObject(e.object.get());impl_->entries.erase(i);}
void World::clear(){while(!impl_->entries.empty())remove(impl_->entries.begin()->first);}
void World::step(float dt){if(!std::isfinite(dt)||dt<0||dt>.25f)throw std::invalid_argument("invalid physics timestep");if(dt>0)impl_->world.stepSimulation(dt,0);}
void World::moveCharacter(BodyId id,Vec3 displacement){if(!finite(displacement))throw std::invalid_argument("invalid displacement");auto&e=impl_->entries.at(id);if(!e.controller)throw std::invalid_argument("not a character");e.controller->setWalkDirection(v(displacement));}
void World::jump(BodyId id,float speed,bool airborne){if(!std::isfinite(speed)||speed<=0)throw std::invalid_argument("invalid jump speed");auto&e=impl_->entries.at(id);if(!e.controller)throw std::invalid_argument("not a character");if(airborne||grounded(id))e.controller->jump(btVector3{0,speed,0});}
bool World::grounded(BodyId id)const{
    auto&e=impl_->entries.at(id);if(!e.controller||e.controller->getLinearVelocity().y()>.05f)return false;
    auto from=e.object->getWorldTransform(),to=from;to.setOrigin(from.getOrigin()-btVector3{0,.05f,0});
    struct Ground:btCollisionWorld::ClosestConvexResultCallback{
        const btCollisionObject*self;float minNormal;
        Ground(const btVector3&from,const btVector3&to,const btCollisionObject*object,float slope):ClosestConvexResultCallback(from,to),self(object),minNormal(std::cos(slope)){}
        bool needsCollision(btBroadphaseProxy*proxy)const override{auto*object=static_cast<const btCollisionObject*>(proxy->m_clientObject);return object&&object!=self&&object->hasContactResponse()&&ClosestConvexResultCallback::needsCollision(proxy);}
        btScalar addSingleResult(btCollisionWorld::LocalConvexResult&result,bool world)override{auto normal=world?result.m_hitNormalLocal:result.m_hitCollisionObject->getWorldTransform().getBasis()*result.m_hitNormalLocal;if(normal.y()<minNormal)return 1;return ClosestConvexResultCallback::addSingleResult(result,world);}
    } callback(from.getOrigin(),to.getOrigin(),e.object.get(),e.maxSlope);
    callback.m_collisionFilterGroup=e.desc.group;callback.m_collisionFilterMask=e.desc.mask;impl_->world.convexSweepTest(static_cast<btConvexShape*>(e.shape.get()),from,to,callback,0);return callback.hasHit();
}
Vec3 World::position(BodyId id)const{auto&e=impl_->entries.at(id);return v(e.object->getWorldTransform().getOrigin())-Vec3{0,e.footOffset,0};}
void World::position(BodyId id,Vec3 p){if(!finite(p))throw std::invalid_argument("invalid position");auto&e=impl_->entries.at(id);auto t=e.object->getWorldTransform();t.setOrigin(v(p+Vec3{0,e.footOffset,0}));if(e.controller){e.controller->reset(&impl_->world);e.controller->warp(t.getOrigin());e.object->setWorldTransform(t);}else {e.object->setWorldTransform(t);if(e.motion)e.motion->setWorldTransform(t);e.object->activate();}impl_->world.updateSingleAabb(e.object.get());}
Vec3 World::velocity(BodyId id)const{auto&e=impl_->entries.at(id);if(auto b=btRigidBody::upcast(e.object.get()))return v(b->getLinearVelocity());return {};}
void World::velocity(BodyId id,Vec3 p){if(!finite(p))throw std::invalid_argument("invalid velocity");auto&e=impl_->entries.at(id);auto b=btRigidBody::upcast(e.object.get());if(!b)throw std::invalid_argument("not a rigid body");b->setLinearVelocity(v(p));b->activate();}
std::optional<Hit> World::raycast(Vec3 from,Vec3 to,uint16_t mask)const{if(!finite(from)||!finite(to))throw std::invalid_argument("invalid ray");btCollisionWorld::ClosestRayResultCallback cb(v(from),v(to));cb.m_collisionFilterMask=mask;impl_->world.rayTest(v(from),v(to),cb);if(!cb.hasHit())return {};return Hit{impl_->id(cb.m_collisionObject),v(cb.m_hitPointWorld),v(cb.m_hitNormalWorld),cb.m_closestHitFraction};}
std::vector<BodyId> World::overlaps(BodyId id)const{
    auto&e=impl_->entries.at(id);if(!e.desc.trigger)throw std::invalid_argument("not a trigger");std::vector<BodyId> ids;
    struct Contact:btCollisionWorld::ContactResultCallback{bool hit=false;btScalar addSingleResult(btManifoldPoint&p,const btCollisionObjectWrapper*,int,int,const btCollisionObjectWrapper*,int,int)override{hit=hit||p.getDistance()<=0;return 0;}};
    for(auto&[other,b]:impl_->entries)if(other!=id&&(e.desc.group&b.desc.mask)&&(b.desc.group&e.desc.mask)){Contact cb;impl_->world.contactPairTest(e.object.get(),b.object.get(),cb);if(cb.hit)ids.push_back(other);}return ids;
}
std::vector<BodyDesc> World::snapshot()const{std::vector<BodyDesc> result;for(auto&[id,e]:impl_->entries)if(!e.controller){auto d=e.desc;d.position=position(id);d.velocity=velocity(id);result.push_back(d);}return result;}
}
