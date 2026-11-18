#include "rme/render/FrameGraph.hpp"
#include <cstdio>
#include <map>
#include <stdexcept>
using namespace rme;
using S=rhi::ResourceState;
struct Commands final:rhi::CommandList {
    std::vector<std::string> names;
    std::map<uint64_t,S> states;
    std::map<uint64_t,rhi::BufferState> bufferStates;
    void transition(rhi::Buffer b,rhi::BufferState s)override{bufferStates[b.value]=s;++transitions;}
    unsigned transitions=0,ends=0;
    void transition(rhi::Texture t,S s)override{states[t.value]=s;++transitions;}
    void beginPass(std::string_view name)override{names.emplace_back(name);}
    void endPass()override{++ends;}
};
int main(){
    int failed=0;auto check=[&](bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failed;};
    std::string error;
    FrameGraph g;auto a=g.importTexture("ping",{1}),b=g.importTexture("pong",{2}),out=g.importTexture("output",{3}),unused=g.importTexture("unused",{4});
    g.addPass("producer",{FrameGraph::write(a)},{});
    g.addPass("dead branch",{FrameGraph::write(unused)},{});
    g.addPass("horizontal",{FrameGraph::read(a),FrameGraph::write(b)},{});
    g.addPass("vertical",{FrameGraph::read(b),FrameGraph::write(a)},{});
    g.addPass("composite",{FrameGraph::read(a),FrameGraph::write(out)},{});
    g.exportTexture(out,S::Present);
    check(g.compile(error),"compile ping-pong resource reuse");
    check(g.passOrder()==std::vector<std::string>{"producer","horizontal","vertical","composite"},"stable hazard order and dead-branch culling");
    check(g.lifetimes()[a].first==0&&g.lifetimes()[a].last==3&&g.lifetimes()[unused].first==-1,"resource lifetimes exclude culled work");
    Commands commands;g.execute(commands);
    check(commands.names==g.passOrder()&&commands.ends==4&&commands.states[3]==S::Present,"execute real callbacks through RHI and export final state");
    check(g.dot().find("dead branch")!=std::string::npos&&g.dot().find("style=dashed")!=std::string::npos,"inspectable graph output includes culled nodes");
    FrameGraph missing;auto m=missing.importTexture("missing",{1});missing.addPass("read",{FrameGraph::read(m)},{},true);
    check(!missing.compile(error)&&error.find("read before")!=std::string::npos,"uninitialized reads rejected");
    FrameGraph external;auto e=external.importTexture("external",{1},true);external.addPass("read",{FrameGraph::read(e)},{},true);
    check(external.compile(error),"initialized imported textures may be read");
    FrameGraph cycle;auto first=cycle.addPass("a",{},{},true),second=cycle.addPass("b",{},{},true);
    cycle.dependsOn(first,second);cycle.dependsOn(second,first);check(!cycle.compile(error),"dependency cycles rejected");
    FrameGraph invalid;invalid.addPass("bad",{FrameGraph::read(999)},{},true);check(!invalid.compile(error),"invalid resource handles rejected");
    FrameGraph feedback;auto f=feedback.importTexture("feedback",{1},true);feedback.addPass("illegal",{FrameGraph::read(f),FrameGraph::write(f)},{},true);
    check(!feedback.compile(error),"same-pass texture feedback rejected");
    FrameGraph aliases;aliases.importTexture("one",{1},true);aliases.importTexture("two",{1},true);
    check(!aliases.compile(error),"undeclared native aliasing rejected");
    FrameGraph mismatch;auto n=mismatch.importTexture("wrong state",{1},true);mismatch.addPass("bad",{FrameGraph::read(n,S::DepthWrite)},{},true);
    check(!mismatch.compile(error),"read/write declaration must match state");
    FrameGraph null;null.importTexture("null",{});check(!null.compile(error),"null imported texture rejected");
    g.addPass("late mutation",{},{},true);bool threw=false;
    try{g.execute(commands);}catch(const std::logic_error&){threw=true;}check(threw,"mutating a compiled graph requires recompilation");
    FrameGraph callbacks;callbacks.addPass("throwing",{},[](auto&){throw std::runtime_error("test");},true);callbacks.compile(error);
    Commands failing;try{callbacks.execute(failing);}catch(const std::runtime_error&){}
    check(failing.ends==1,"backend pass marker closes when callback throws");
    FrameGraph gpu;auto args=gpu.importBuffer("draw arguments",{7});auto bounds=gpu.importBuffer("bounds",{8},true);auto color=gpu.importTexture("color",{7});
    gpu.addPass("cull",{FrameGraph::readBuffer(bounds),FrameGraph::writeBuffer(args)},{});
    gpu.addPass("draw",{FrameGraph::readBuffer(args,rhi::BufferState::Indirect),FrameGraph::write(color)},{});
    gpu.exportTexture(color,S::Present);check(gpu.compile(error),"compute to indirect dependencies compile with separate texture/buffer namespaces");
    Commands gpuCommands;gpu.execute(gpuCommands);check(gpuCommands.names==std::vector<std::string>{"cull","draw"}&&gpuCommands.bufferStates[7]==rhi::BufferState::Indirect,"compute writes become indirect reads before draw");
    FrameGraph bufferOnly;auto result=bufferOnly.importBuffer("result",{1});bufferOnly.addPass("produce",{FrameGraph::writeBuffer(result)},{});bufferOnly.exportBuffer(result,rhi::BufferState::CopySource);check(bufferOnly.compile(error)&&bufferOnly.passOrder().size()==1,"buffer export retains compute producer");
    FrameGraph invalidBuffer;auto ib=invalidBuffer.importBuffer("uninitialized",{1});invalidBuffer.addPass("draw",{FrameGraph::readBuffer(ib,rhi::BufferState::Indirect)},{},true);check(!invalidBuffer.compile(error),"uninitialized indirect arguments rejected");
    FrameGraph wrongType;auto wt=wrongType.importBuffer("buffer",{1},true);wrongType.addPass("bad",{FrameGraph::read(wt)},{},true);check(!wrongType.compile(error),"texture declaration cannot name buffer");
    FrameGraph aliasesBuffer;aliasesBuffer.importBuffer("one",{1},true);aliasesBuffer.importBuffer("two",{1},true);check(!aliasesBuffer.compile(error),"buffer alias imported twice rejected");
    return failed?1:0;
}
