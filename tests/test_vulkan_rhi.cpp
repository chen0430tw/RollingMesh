// Registry/state validation only: deliberately never calls Vulkan or opens a GPU.
#include "../vulkan/vulkan_rhi.hpp"
#include <cstdio>
#include <stdexcept>
using namespace rmevk;
using State=rme::rhi::ResourceState;
int main(){
    int failures=0;auto check=[&](bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;};
    VulkanTextureRegistry textures;auto fake=reinterpret_cast<VkImage>(uintptr_t(1));
    auto handle=textures.import(fake,VK_IMAGE_ASPECT_DEPTH_BIT,State::ShaderRead,"depth");
    check(handle==textures.import(fake,VK_IMAGE_ASPECT_DEPTH_BIT,State::ShaderRead,"same"),"reimport preserves resource identity");
    VulkanCommandList commands(VK_NULL_HANDLE,textures);
    commands.transition(handle,State::ShaderRead);
    check(commands.barriers()==0,"read-after-read emits no barrier or GPU call");
    bool threw=false;try{commands.transition(handle,State::ColorWrite);}catch(const std::invalid_argument&){threw=true;}
    check(threw,"color-write on depth texture is rejected before recording");
    textures.clear();threw=false;try{commands.transition(handle,State::ShaderRead);}catch(const std::invalid_argument&){threw=true;}
    check(threw,"old handles become invalid after registry reset");
    auto replacement=textures.import(fake,VK_IMAGE_ASPECT_COLOR_BIT,State::ShaderRead,"replacement");
    check(replacement!=handle,"reused native image has a new generation");
    threw=false;try{textures.import(VK_NULL_HANDLE,VK_IMAGE_ASPECT_COLOR_BIT,State::Undefined,"null");}catch(const std::invalid_argument&){threw=true;}
    check(threw,"null native image import rejected");
    threw=false;try{textures.import(fake,VK_IMAGE_ASPECT_DEPTH_BIT,State::ShaderRead,"wrong");}catch(const std::logic_error&){threw=true;}
    check(threw,"inconsistent image aspect import rejected");
    commands.beginPass("no device marker");commands.endPass();
    return failures?1:0;
}
