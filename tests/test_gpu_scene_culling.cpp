#define NOMINMAX
#include "rme/render/GpuSceneCulling.hpp"
#include <windows.h>
#include <cstdio>
int main(int argc,char**argv){try{
    using namespace rme;using namespace rme::rhi;
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"RME_CullingTest";RegisterClassW(&wc);HWND window=CreateWindowW(wc.lpszClassName,L"culling",WS_OVERLAPPEDWINDOW,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);
    bool vk=argc>1&&std::string(argv[1])=="vulkan";auto d=vk?createVulkanDevice({window,64,64,true,false}):createD3D12Device({window,64,64,true,false});
    {GpuSceneCulling cull(*d,RME_RHI_SHADER_DIR);std::vector<GpuDrawCandidate> draws(3);
    for(auto&c:draws){c.minimum={-.5f,-.5f,.25f,0};c.maximum={.5f,.5f,.75f,1};c.ranges[0]={6,0,0,0};}
    draws[1].minimum[0]=2;draws[1].maximum[0]=3;draws[2].maximum[3]=2;draws[2].ranges[1]={3,6,0,0};draws[2].errors[1]=.0001f;
    cull.prepare(draws);float identity[16]{};for(int i=0;i<4;++i)identity[i*5]=1;FrameGraph graph;auto result=cull.addPass(graph,identity,100);graph.exportBuffer(result,BufferState::CopySource);std::string error;if(!graph.compile(error))throw std::runtime_error(error);auto cmd=d->createCommands();graph.execute(*cmd);cmd->close();d->graphicsQueue().submit(*cmd);auto args=cull.readArguments();
    if(args.size()!=3||args[0].instanceCount!=1||args[1].instanceCount!=0||args[2].indexCount!=3||args[2].firstIndex!=6)throw std::runtime_error("GPU visibility/LOD differs from reference");
    if(d->validationErrors())throw std::runtime_error("GPU validation error");std::printf("PASS GPU visibility and screen-error LOD with graph buffer barriers\n");}
    d.reset();DestroyWindow(window);return 0;
}catch(const std::exception&e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
