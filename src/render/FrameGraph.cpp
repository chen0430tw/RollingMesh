#include "rme/render/FrameGraph.hpp"
#include <algorithm>
#include <sstream>
#include <stdexcept>
namespace rme {
FrameGraph::Resource FrameGraph::importTexture(std::string name,rhi::Texture texture,bool initialized){compiled_=false;resources_.push_back({std::move(name),texture,initialized});return Resource(resources_.size()-1);}
FrameGraph::Resource FrameGraph::importBuffer(std::string name,rhi::Buffer buffer,bool initialized){compiled_=false;resources_.push_back({std::move(name),{},initialized,buffer});return Resource(resources_.size()-1);}
void FrameGraph::exportBuffer(Resource resource,rhi::BufferState state){compiled_=false;bufferExports_.push_back({resource,state});}
FrameGraph::Pass FrameGraph::addPass(std::string name,std::vector<Use> uses,std::function<void(rhi::CommandList&)> record,bool sideEffect){compiled_=false;nodes_.push_back({std::move(name),std::move(uses),std::move(record),sideEffect});return Pass(nodes_.size()-1);}
void FrameGraph::dependsOn(Pass pass,Pass prerequisite){compiled_=false;explicitEdges_.push_back({prerequisite,pass});}
void FrameGraph::exportTexture(Resource resource,rhi::ResourceState state){compiled_=false;exports_.push_back({resource,state});}
bool FrameGraph::compile(std::string& error) {
    compiled_=false;order_.clear();edges_.clear();lifetimes_.assign(resources_.size(),{});error.clear();
    auto fail=[&](std::string message){error=std::move(message);return false;};
    for(size_t i=0;i<resources_.size();++i) {
        auto& resource=resources_[i];
        if(!resource.texture&&!resource.buffer)return fail("null imported resource: "+resource.name);
        for(size_t j=0;j<i;++j)if((resource.texture&&resource.texture==resources_[j].texture)||(resource.buffer&&resource.buffer==resources_[j].buffer))return fail("resource alias imported twice: "+resource.name);
    }
    auto edge=[&](Pass a,Pass b){if(a!=b && std::find(edges_.begin(),edges_.end(),std::pair<Pass,Pass>{a,b})==edges_.end())edges_.push_back({a,b});};
    std::vector<int> writer(resources_.size(),-1);
    std::vector<std::vector<Pass>> readers(resources_.size());
    for(Pass p=0;p<nodes_.size();++p) {
        std::vector<Resource> seen;
        for(auto use:nodes_[p].uses) {
            if(use.resource>=resources_.size())return fail("invalid resource in "+nodes_[p].name);
            if(std::find(seen.begin(),seen.end(),use.resource)!=seen.end())return fail("resource used twice in one pass: "+nodes_[p].name);
            seen.push_back(use.resource);
            if(resources_[use.resource].buffer) {
                if(use.state!=rhi::ResourceState::Undefined||use.bufferState==rhi::BufferState::Undefined||use.write!=rhi::isWrite(use.bufferState))return fail("invalid buffer access/state in "+nodes_[p].name);
            }else if(use.bufferState!=rhi::BufferState::Undefined||use.state==rhi::ResourceState::Undefined||use.state==rhi::ResourceState::Present||use.write!=rhi::isWrite(use.state))return fail("invalid texture access/state in "+nodes_[p].name);
            auto id=use.resource;
            if(!use.write) {
                if(writer[id]<0&&!resources_[id].initialized)return fail("read before first write: "+resources_[id].name+" in "+nodes_[p].name);
                if(writer[id]>=0)edge(Pass(writer[id]),p);
                readers[id].push_back(p);
            } else {
                if(writer[id]>=0)edge(Pass(writer[id]),p);
                for(Pass reader:readers[id])edge(reader,p); // WAR, including ping-pong reuse
                readers[id].clear();writer[id]=int(p);
            }
        }
    }
    for(auto [a,b]:explicitEdges_) {
        if(a>=nodes_.size()||b>=nodes_.size()||a==b)return fail("invalid explicit pass dependency");
        edge(a,b);
    }
    std::vector<bool> live(nodes_.size(),false);
    std::vector<Pass> stack;
    for(Pass p=0;p<nodes_.size();++p)if(nodes_[p].sideEffect)stack.push_back(p);
    for(auto [id,state]:exports_) {
        if(id>=resources_.size()||!resources_[id].texture||state==rhi::ResourceState::Undefined)return fail("invalid exported texture");
        if(writer[id]>=0)stack.push_back(Pass(writer[id]));
        else if(!resources_[id].initialized)return fail("uninitialized exported resource: "+resources_[id].name);
    }
    for(auto [id,state]:bufferExports_) {
        if(id>=resources_.size()||!resources_[id].buffer||state==rhi::BufferState::Undefined)return fail("invalid exported buffer");
        if(writer[id]>=0)stack.push_back(Pass(writer[id]));
        else if(!resources_[id].initialized)return fail("uninitialized exported buffer: "+resources_[id].name);
    }
    while(!stack.empty()) {
        Pass p=stack.back();stack.pop_back();if(live[p])continue;live[p]=true;
        for(auto [a,b]:edges_)if(b==p)stack.push_back(a);
    }
    // Detect cycles even in culled branches: invalid graphs must not be hidden.
    std::vector<unsigned> degree(nodes_.size(),0);
    for(auto [a,b]:edges_)++degree[b];
    std::vector<bool> visited(nodes_.size(),false);size_t count=0;
    for(;;) {
        Pass next=Pass(nodes_.size());
        for(Pass p=0;p<nodes_.size();++p)if(!visited[p]&&degree[p]==0){next=p;break;}
        if(next==nodes_.size())break;
        visited[next]=true;++count;if(live[next])order_.push_back(next);
        for(auto [a,b]:edges_)if(a==next)--degree[b];
    }
    if(count!=nodes_.size())return fail("frame graph contains a dependency cycle");
    for(size_t i=0;i<order_.size();++i)for(auto use:nodes_[order_[i]].uses) {
        auto& life=lifetimes_[use.resource];if(life.first<0)life.first=int(i);life.last=int(i);
    }
    compiled_=true;return true;
}
void FrameGraph::execute(rhi::CommandList& commands)const {
    if(!compiled_)throw std::logic_error("execute requires a compiled frame graph");
    for(Pass p:order_) {
        const auto& node=nodes_[p];
        for(auto use:node.uses){auto&r=resources_[use.resource];if(r.buffer)commands.transition(r.buffer,use.bufferState);else commands.transition(r.texture,use.state);}
        commands.beginPass(node.name);
        try {if(node.record)node.record(commands);}catch(...){commands.endPass();throw;}
        commands.endPass();
    }
    for(auto [id,state]:exports_)commands.transition(resources_[id].texture,state);
    for(auto [id,state]:bufferExports_)commands.transition(resources_[id].buffer,state);
}
std::vector<std::string> FrameGraph::passOrder()const {std::vector<std::string> names;for(auto p:order_)names.push_back(nodes_[p].name);return names;}
std::string FrameGraph::dot()const {
    auto quote=[](const std::string& text){std::string s;for(char c:text){if(c=='"'||c=='\\')s+='\\';s+=(c=='\n'?' ':c);}return s;};
    std::ostringstream out;out<<"digraph RME {\n  rankdir=LR;\n";
    for(Pass p=0;p<nodes_.size();++p) {
        bool live=std::find(order_.begin(),order_.end(),p)!=order_.end();
        out<<"  p"<<p<<" [shape=box,label=\""<<quote(nodes_[p].name)<<"\",style="<<(live?"solid":"dashed")<<"];\n";
    }
    for(auto [a,b]:edges_)out<<"  p"<<a<<" -> p"<<b<<";\n";
    for(size_t r=0;r<resources_.size();++r) {
        out<<"  r"<<r<<" [shape=ellipse,label=\""<<quote(resources_[r].name);
        if(r<lifetimes_.size())out<<" ["<<lifetimes_[r].first<<","<<lifetimes_[r].last<<"]";
        out<<"\"];\n";
        for(Pass p=0;p<nodes_.size();++p)for(auto use:nodes_[p].uses)if(use.resource==r) {
            out<<"  "<<(use.write?"p":"r")<<(use.write?p:r)<<" -> "<<(use.write?"r":"p")<<(use.write?r:p)<<" [style=dotted,label=\""<<(resources_[r].buffer?rhi::stateName(use.bufferState):rhi::stateName(use.state))<<"\"];\n";
        }
    }
    return out.str()+"}\n";
}
}
