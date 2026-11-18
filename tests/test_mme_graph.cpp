#include "rme/math/Camera.hpp"
#include "rme/mmd/MmdEffect.hpp"
#include "rme/mmd/MmdRenderer.hpp"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <fstream>
using namespace rme;
using namespace rme::rhi;
void require(bool ok, const std::string &text)
{
    if (!ok)
        throw std::runtime_error(text);
}
std::string package(const char *name)
{
    return std::string(RME_MME_EFFECT_DIR) + "/" + name + "/effect.rmefx";
}
void runGraph(RenderDevice &device, FrameGraph &graph, GraphicsCommandList &commands)
{
    std::string error;
    require(graph.compile(error), error);
    graph.execute(commands);
    commands.close();
    auto ticket = device.graphicsQueue().submit(commands);
    device.graphicsQueue().fence().wait(ticket);
}
int main(int argc, char **argv)
{
    try
    {
        DeviceDesc desc;
        desc.validation = true;
        desc.vsync = false;
        auto d = argc > 1 && std::string(argv[1]) == "d3d12" ? createD3D12Device(desc) : createVulkanDevice(desc);
        const uint32_t width = 64, height = 64;
        std::vector<uint8_t> pixels(width * height * 4, 255);
        for (size_t i = 0; i < pixels.size(); i += 4)
        {
            pixels[i] = uint8_t((i / 4) % width * 3);
            pixels[i + 1] = uint8_t((i / 4) / width * 3);
            pixels[i + 2] = 80;
        }
        auto source = d->createTexture({width, height, 1, 1, Format::RGBA8, TextureUsage::Sampled, "MME graph input"},
                                       bytes(pixels));
        {
            mmd::Effect effect(*d, package("mrt_gbuffer"));
            FrameGraph graph;
            auto input = graph.importTexture("source", source, true);
            auto output = effect.addPasses(graph, input, source, width, height, 0, 0);
            graph.exportTexture(output.resource, ResourceState::ShaderRead);
            auto cmd = d->createCommands();
            cmd->reset();
            runGraph(*d, graph, *cmd);
            for (auto name : {"A", "B", "C", "D"})
            {
                auto actual = d->readTexture(effect.namedTexture(name));
                for (size_t i = 0; i < actual.size(); ++i)
                {
                    int expected = 255;
                    if (i % 4 < 3)
                    {
                        if (std::string(name) == "A")
                            expected = pixels[i];
                        else if (std::string(name) == "B")
                            expected = 255 - pixels[i];
                        else if (std::string(name) == "C")
                            expected = pixels[i - i % 4 + 2 - i % 4];
                        else
                            expected = int(pixels[i] * .5f + .5f);
                    }
                    require(std::abs(int(actual[i]) - expected) <= 1,
                            "MRT output differs from CPU reference: " + std::string(name));
                }
            }
        }
        auto dir = std::filesystem::path(RME_MMD_FIXTURE_DIR);
        mmd::Model model((dir / "triangle.pmx").string());
        auto controls = std::make_shared<mmd::ControlObjects>();
        controls->bindModel("triangle.pmx", model);
        {
            model.loadMotion((dir / "pose.vmd").string());
            for (int i = 0; i < 32; ++i)
                model.advance(1.f / 64, false);
            auto morph = controls->resolve("triangle.pmx", "smile", "float");
            require(morph && std::abs((*morph)[0] - .5f) < .001, "live VMD morph not resolved");
            auto bone = controls->resolve("triangle.pmx", "root", "matrix");
            require(bone && std::abs((*bone)[12] - .225f) < .001, "world-space bone translation wrong");
            mmd::Effect effect(*d, package("control_matrix"));
            effect.setControlObjects(controls);
            FrameGraph graph;
            auto input = graph.importTexture("source", source, true);
            auto out = effect.addPasses(graph, input, source, width, height, 0, 0);
            graph.exportTexture(out.resource, ResourceState::ShaderRead);
            auto cmd = d->createCommands();
            cmd->reset();
            runGraph(*d, graph, *cmd);
            auto image = d->readTexture(out.texture);
            require(std::abs(int(image[0]) - 180) <= 1 && std::abs(int(image[1]) - 57) <= 1 && image[2] == 255,
                    "controller matrix/bool shader binding differs from CPU pose reference");
            controls->setVisible("triangle.pmx", false);
            auto visible = controls->resolve("triangle.pmx", "", "bool");
            require(visible && (*visible)[0] == 0, "visibility controller not resolved");
            controls->setVisible("triangle.pmx", true);
            require(!controls->resolve("missing.pmx", "smile", "float"), "missing controller not reported");
        }
        model.reset();
        controls->setValue("ray_controller.pmx", "SunLight+", std::array<float, 1>{0});
        controls->setValue("ray_controller.pmx", "Exposure+", std::array<float, 1>{0});
        controls->setValue("offscreen_gbuffer.x", "Tint", std::array<float, 1>{0});
        {
            mmd::Renderer renderer(*d, model, RME_RHI_SHADER_DIR);
            mmd::Effect effect(*d, package("offscreen_gbuffer"));
            effect.setControlObjects(controls);
            Camera camera({0, .9f, -3}, {0, .9f, 0}, {0, 1, 0}, .78539816f, 1, .02f, 100);
            float vp[16];
            camera.viewProj(vp);
            auto render = [&](bool visible, std::string objectName = "triangle.pmx") {
                auto cmd = d->createCommands();
                cmd->reset();
                renderer.prepare(*cmd);
                mmd::Effect::Object actor{objectName, &renderer, visible};
                effect.setScene(std::span(&actor, 1), vp, {0, .9f, -3});
                FrameGraph graph;
                auto input = graph.importTexture("source", source, true);
                auto out = effect.addPasses(graph, input, source, width, height, 0, 1.f / 60);
                graph.exportTexture(out.resource, ResourceState::ShaderRead);
                std::string error;
                require(graph.compile(error), error);
                graph.execute(*cmd);
                cmd->close();
                auto ticket = d->graphicsQueue().submit(*cmd);
                renderer.submitted(ticket);
                d->graphicsQueue().fence().wait(ticket);
                return d->readTexture(out.texture);
            };
            auto excluded = render(true, "hidden_controller.pmx");
            require(excluded == pixels, "DefaultEffect wildcard hide rule did not apply");
            effect.setControlObjects(controls, "triangle.pmx");
            auto selfHidden = render(true);
            require(selfHidden == pixels, "DefaultEffect self=hide rule did not apply");
            effect.setControlObjects(controls);
            auto empty = render(false);
            require(empty == pixels, "hidden offscreen objects changed scene or left stale MRT data");
            auto dark = render(true);
            auto mask = d->readTexture(effect.namedTexture("Mask"));
            size_t covered = 0;
            double before = 0;
            for (size_t i = 0; i < mask.size(); i += 4)
                if (mask[i + 3])
                {
                    ++covered;
                    before += mask[i];
                }
            require(covered > 10, "offscreen re-render produced no geometry");
            require(dark != pixels, "offscreen results not composited");
            auto upper = render(true, "TRIANGLE.PMX");
            require(upper == dark, "object filename matching must ignore ASCII case");
            controls->setValue("ray_controller.pmx", "SunLight+", std::array<float, 1>{1});
            auto light = render(true);
            mask = d->readTexture(effect.namedTexture("Mask"));
            double after = 0;
            for (size_t i = 0; i < mask.size(); i += 4)
                if (mask[i + 3])
                    after += mask[i];
            require(after > before && light != dark, "controller scalar did not change offscreen material");
            controls->setValue("triangle.pmx", "smile", std::array<float, 1>{1});
            auto morph = controls->resolve("triangle.pmx", "smile", "float");
            require(morph && (*morph)[0] > .99f, "control write did not reach actual model morph");
            auto changed = render(true);
            require(changed != light, "live morph or (self) control did not affect re-render");
            controls->setValue("ray_controller.pmx", "SunLight+", std::array<float, 1>{0});
            auto ownerBase = render(true);
            controls->setValue("offscreen_gbuffer.x", "Tint", std::array<float, 1>{1});
            auto owner = render(true);
            require(owner != ownerBase, "OffscreenOwner controller not bound");
            auto cleared = render(false);
            require(cleared == pixels, "offscreen hidden frame retained old geometry");
        }
        // A controlled constant-depth occluder isolates reception on the MMD surface.
        // The HDR image is copied to RGBA8 for the public readback contract.
        {
            mmd::Model receiver((dir / "triangle.pmx").string());
            mmd::Renderer renderer(*d,receiver,RME_RHI_SHADER_DIR,Format::RGBA16Float);
            rs::Lighting light;light.ambient=.1f;light.lights[0].direction=receiver.vertices()[0].normal*-1.f;
            renderer.setLighting(light);
            auto hdr=d->createTexture({width,height,1,1,Format::RGBA16Float,TextureUsage::Color|TextureUsage::Sampled,"MMD HDR receiver"});
            auto depth=d->createTexture({width,height,1,1,Format::Depth32,TextureUsage::Depth,"MMD receiver depth"});
            auto out=d->createTexture({width,height,1,1,Format::RGBA8,TextureUsage::Color|TextureUsage::CopySource,"MMD receiver readback"});
            auto sun=d->createTexture({2,2,1,1,Format::Depth32,TextureUsage::Depth|TextureUsage::Sampled,"controlled sun depth"});
            std::array<float,20> sunData{};sunData[0]=sunData[5]=.1f;sunData[14]=.5f;sunData[15]=1;sunData[16]=2;sunData[17]=.0007f;sunData[18]=1;sunData[19]=0;
            auto uniform=d->createBuffer({sizeof(sunData),BufferUsage::Uniform,Memory::DeviceLocal,"controlled sun projection"},bytes(sunData));
            auto shader=[&](const char*stage){std::ifstream file(std::filesystem::path(RME_RHI_SHADER_DIR)/(std::string("fullscreen.")+stage+(d->backend()==Backend::Vulkan?".vk":".dx")),std::ios::binary);require(bool(file),"missing copy shader");return std::vector<uint8_t>{std::istreambuf_iterator<char>(file),{}};};
            PipelineDesc copy;copy.vertex=shader("vs");copy.pixel=shader("ps");copy.colors={Format::RGBA8};copy.depthTest=copy.depthWrite=false;copy.bindings={{0,BindingType::Texture},{8,BindingType::Sampler}};
            auto pipeline=d->createPipeline(copy);Binding binding{0,hdr};auto group=d->createBindings(pipeline,std::span(&binding,1));
            Camera camera({0,.5f,-3},{0,.5f,0},{0,1,0},.78539816f,1,.02f,100);float vp[16];camera.viewProj(vp);
            auto render=[&](float occluder,bool enabled){
                renderer.setSunShadow(enabled?sun:Texture{},enabled?uniform:Buffer{});
                auto cmd=d->createCommands();cmd->reset();renderer.prepare(*cmd);cmd->transition(uniform,BufferState::UniformRead);
                FrameGraph graph;auto h=graph.importTexture("MMD HDR",hdr),z=graph.importTexture("MMD depth",depth),s=graph.importTexture("sun",sun),o=graph.importTexture("readback",out);
                graph.addPass("constant occluder",{FrameGraph::write(s,ResourceState::DepthWrite)},[&](CommandList&){Rendering r;r.depth=sun;r.clearDepth=occluder;cmd->beginRendering(r);cmd->endRendering();});
                renderer.addPasses(graph,h,hdr,z,depth,vp,{0,.5f,-3},true,false,enabled?std::optional<FrameGraph::Resource>(s):std::nullopt);
                graph.addPass("HDR to RGBA8",{FrameGraph::read(h),FrameGraph::write(o)},[&](CommandList&){Rendering r;r.colors={{out}};cmd->beginRendering(r);cmd->setPipeline(pipeline);cmd->setBindings(group);cmd->draw(3);cmd->endRendering();});graph.exportTexture(o,ResourceState::CopySource);
                std::string error;require(graph.compile(error),error);graph.execute(*cmd);cmd->close();auto ticket=d->graphicsQueue().submit(*cmd);renderer.submitted(ticket);d->graphicsQueue().fence().wait(ticket);return d->readTexture(out);
            };
            auto visible=render(1,true),blocked=render(0,true),disabled=render(0,false);
            uint64_t lit=0,dark=0;for(size_t i=0;i<visible.size();++i)if(i%4!=3){lit+=visible[i];dark+=blocked[i];}
            require(lit>dark+1000,"MMD HDR receiver did not darken under the controlled sun occluder");
            require(visible==disabled,"disabled MMD sun must match unobstructed directional lighting");
            d->graphicsQueue().waitIdle();d->destroy(group);d->destroy(pipeline);d->destroy(hdr);d->destroy(depth);d->destroy(out);d->destroy(sun);d->destroy(uniform);
            std::cout<<"MMD shared HDR sun reception, disabled fallback and graph dependencies: PASS\n";
        }
        d->destroy(source);
        d->graphicsQueue().waitIdle();
        require(d->validationErrors() == 0, "native validation errors");
        std::cout
            << "Four MRT CPU reference, live VMD/bone/morph controllers, offscreen redraw/hide/clear/owner: PASS\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
