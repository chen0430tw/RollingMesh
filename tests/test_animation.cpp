#include "rme/asset/GltfModel.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
#include <cstring>
#include <chrono>
#include <cmath>
#include <cstdio>
using namespace rme;
namespace fs=std::filesystem;
int errors=0;
void check(bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++errors;}
struct Fixture {
    std::vector<unsigned char> bytes;
    std::vector<std::string> views,accessors;
    int add(std::vector<float> values,int count,const char* type) {
        while(bytes.size()%4)bytes.push_back(0);
        size_t offset=bytes.size();bytes.resize(offset+values.size()*sizeof(float));
        std::memcpy(bytes.data()+offset,values.data(),values.size()*sizeof(float));
        views.push_back("{\"buffer\":0,\"byteOffset\":"+std::to_string(offset)+",\"byteLength\":"+std::to_string(values.size()*4)+"}");
        int id=int(accessors.size());
        accessors.push_back("{\"bufferView\":"+std::to_string(views.size()-1)+",\"componentType\":5126,\"count\":"+std::to_string(count)+",\"type\":\""+type+"\"}");
        return id;
    }
    std::string list(const std::vector<std::string>& v) {
        std::string out="[";for(size_t i=0;i<v.size();++i){if(i)out+=",";out+=v[i];}return out+"]";
    }
    fs::path write() {
        int pos=add({0,0,0,1,0,0,0,1,0},3,"VEC3");
        int weights=add({1,0,0,0,1,0,0,0,1,0,0,0},3,"VEC4");
        int joints=add(std::vector<float>(12,0),3,"VEC4");
        // JOINTS uses uint16_t, padded inside the view; preserve byte offsets.
        auto at=accessors[joints].find("5126");accessors[joints].replace(at,4,"5123");
        int time=add({0,1},2,"SCALAR");
        int translation=add({0,0,0,2,0,0},2,"VEC3");
        int scale=add({1,1,1,3,3,3},2,"VEC3");
        int rotation=add({0,0,0,1,0,0,1,0},2,"VEC4");
        int cubicTime=add({0,2},2,"SCALAR");
        int cubic=add({0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,0,0,0},6,"VEC3");
        auto clip=[&](int input,int output,const char* path,const char* interpolation){
            return "{\"samplers\":[{\"input\":"+std::to_string(input)+",\"output\":"+std::to_string(output)+",\"interpolation\":\""+interpolation+"\"}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\""+path+"\"}}]}";
        };
        std::vector<std::string> clips={clip(time,translation,"translation","LINEAR"),clip(time,scale,"scale","LINEAR"),clip(time,rotation,"rotation","LINEAR"),clip(cubicTime,cubic,"translation","CUBICSPLINE"),clip(time,translation,"translation","STEP")};
        std::string json="{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"mesh.bin\",\"byteLength\":"+std::to_string(bytes.size())+"}],\"bufferViews\":"+list(views)+",\"accessors\":"+list(accessors)+",\"nodes\":[{\"mesh\":0,\"skin\":0},{}],\"skins\":[{\"joints\":[1]}],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":"+std::to_string(pos)+",\"WEIGHTS_0\":"+std::to_string(weights)+",\"JOINTS_0\":"+std::to_string(joints)+"}}]}],\"animations\":"+list(clips)+"}";
        auto folder=fs::temp_directory_path()/("rme_animation_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directory(folder);
        std::ofstream bin(folder/"mesh.bin",std::ios::binary);bin.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());bin.close();
        std::ofstream(folder/"model.gltf")<<json;
        return folder;
    }
};
int main(){
    Fixture fixture;auto folder=fixture.write();auto model=loadGltf((folder/"model.gltf").string());
    check(model.valid() && model.numJoints==1 && model.animCount==5,"self-contained glTF fixture loads");
    if(model.valid()){
        check(std::fabs(model.animDuration-1)<1e-5f,"clip duration comes from keys, not optional metadata");
        float m[16]{};
        auto pose=[&](float t,int clip){gltfPose(model,t,clip,m,1,0,0,0);};
        pose(.5f,0);check(std::fabs(m[12]-1)<1e-5f,"linear translation without accessor max metadata");
        pose(.5f,1);check(std::fabs(m[12])<1e-5f && std::fabs(m[0]-2)<1e-5f,"changing clips restores unanimated bind channels");
        pose(.25f,2);check(std::fabs(m[0]-.70710678f)<1e-5f,"rotation LINEAR uses quaternion slerp");
        pose(.5f,3);check(std::fabs(m[12]-.3125f)<1e-5f,"cubic spline reads interleaved values and tangents");
        pose(.5f,4);check(std::fabs(m[12])<1e-5f,"STEP holds preceding key");
        pose(-.25f,0);check(std::fabs(m[12]-1.5f)<1e-5f,"negative playback wraps per clip duration");
        gltfPoseBlend(model,.5f,0,.5f,1,.5f,m,1,0,0,0);
        check(std::fabs(m[12]-.5f)<1e-5f && std::fabs(m[0]-1.5f)<1e-5f,"crossfade blends local translation and scale");
        pose(.5f,0);check(std::fabs(m[12]-1)<1e-5f,"sampling remains deterministic after blend");
        float reference[16]{};float error=0;
        for(int clip=0;clip<5;++clip)for(int frame=0;frame<40;++frame){float t=frame*.037f;gltfPose(model,t,clip,m,1,0,0,0);gltfPoseReference(model,t,clip,reference,1,0,0,0);for(int k=0;k<16;++k)error=std::max(error,std::fabs(m[k]-reference[k]));}
        check(error<1e-5f,"ozz matches parent-walk evaluator for all interpolation modes");
        gltfFree(model);
    }
    fs::remove(folder/"model.gltf");fs::remove(folder/"mesh.bin");fs::remove(folder);
    return errors?1:0;
}
