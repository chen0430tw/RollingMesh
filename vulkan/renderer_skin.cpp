#include "vk_engine.hpp"
#include "rme/game/AnimationPlayer.hpp"

namespace rmevk {
// ---- GPU skinning demo: a procedurally-rigged cylinder + waving bone chain ----
// Builds the skinning *system* (skinned vertex buffer, per-frame joint-matrix
// UBOs, skin vertex shader); a real rigged model (glTF/VRM) can reuse it later.
static std::vector<Matrix> gBoneInvBind;       // inverse bind matrix per bone (row-vector / SimpleMath)
static int   gBoneCount = 0;
static float gSegLen    = 0.34f;
static rme::Vec3 gSkinSpot{4.6f, 0.0f, 4.3f};  // world placement of the rig's root (open corner)
static rme::GltfModel gGltf;                   // loaded rigged model (empty -> procedural rig)

static rme::AnimationPlayer gClipPlayer;
static float gPreviousAnimTime=0;

void createSkinDemo() {
    if(const char* enabled=std::getenv("RME_SKIN" );enabled && std::strcmp(enabled,"0")==0)return;
    std::vector<SkinVertex> verts; std::vector<uint32_t> idx;
    // Prefer a real rigged glTF (skeleton + animation); fall back to a procedural rig.
    gGltf = rme::loadGltf("assets/Fox.glb");
    if (gGltf.valid() && gGltf.numJoints <= int(kMaxBones)) {
        gBoneCount = gGltf.numJoints;
        verts.resize(gGltf.vertices.size());
        for (size_t i = 0; i < gGltf.vertices.size(); ++i) {
            const auto& g = gGltf.vertices[i]; SkinVertex& v = verts[i];
            std::memcpy(v.pos, g.pos, sizeof v.pos); std::memcpy(v.nrm, g.nrm, sizeof v.nrm);
            std::memcpy(v.uv,  g.uv,  sizeof v.uv);
            std::memcpy(v.w,   g.w,   sizeof v.w);   std::memcpy(v.j,   g.j,   sizeof v.j);
        }
        idx = gGltf.indices;
        gGltfAnimCount = gGltf.animCount;
        if (const char* a = std::getenv("RME_ANIM")) { int n = std::atoi(a); if (gGltfAnimCount > 0) gGltfAnim = ((n % gGltfAnimCount) + gGltfAnimCount) % gGltfAnimCount; }
    } else {
        if (gGltf.valid()) { std::printf("[skin] gltf %d joints > %u; using procedural rig\n", gGltf.numJoints, kMaxBones); rme::gltfFree(gGltf); }
        // --- procedural cylinder rig (8-bone chain, sine wave) ---
        const int B = 8; gBoneCount = B; gSegLen = 0.34f;
        const float barH = (B - 1) * gSegLen;
        gBoneInvBind.resize(B);
        for (int i = 0; i < B; ++i) gBoneInvBind[i] = Matrix::CreateTranslation(0.0f, -i * gSegLen, 0.0f);
        const int R = 48, C = 14; const float rad = 0.14f;
        for (int ring = 0; ring <= R; ++ring) {
            float y = barH * float(ring) / R;
            float tt = y / gSegLen;
            int lo = std::clamp(int(std::floor(tt)), 0, B - 1);
            int hi = std::min(lo + 1, B - 1);
            float frac = tt - std::floor(tt);
            for (int c = 0; c < C; ++c) {
                float a = 6.2831853f * c / C, nx = std::cos(a), nz = std::sin(a);
                SkinVertex v{};
                v.pos[0] = nx * rad; v.pos[1] = y; v.pos[2] = nz * rad;
                v.nrm[0] = nx; v.nrm[1] = 0.0f; v.nrm[2] = nz;
                v.uv[0] = float(c) / C; v.uv[1] = float(ring) / R;
                v.w[0] = 1.0f - frac; v.w[1] = frac; v.w[2] = 0.0f; v.w[3] = 0.0f;
                v.j[0] = uint32_t(lo); v.j[1] = uint32_t(hi); v.j[2] = 0; v.j[3] = 0;
                verts.push_back(v);
            }
        }
        for (int ring = 0; ring < R; ++ring) for (int c = 0; c < C; ++c) {
            uint32_t a = ring*C + c, b = ring*C + (c+1)%C, d = (ring+1)*C + c, e = (ring+1)*C + (c+1)%C;
            idx.insert(idx.end(), { a, d, e, a, e, b });
        }
    }
    gClipPlayer.clip = gClipPlayer.target = gGltfAnim;
    gSkinIndexCount = uint32_t(idx.size());
    createDeviceBuffer(verts.size()*sizeof(SkinVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gSkinVB, gSkinVM, verts.data());
    createDeviceBuffer(idx.size()*sizeof(uint32_t),     VK_BUFFER_USAGE_INDEX_BUFFER_BIT,  gSkinIB, gSkinIM, idx.data());

    // Per-frame joint UBOs (persistently mapped) + descriptor sets.
    VkDescriptorSetLayoutBinding jb{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1; li.pBindings = &jb;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gSkinSetLayout));
    VkDescriptorPoolSize ps[2]{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight},
                               {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = kFramesInFlight + 1; pi.poolSizeCount = 2; pi.pPoolSizes = ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gSkinPool));
    for (uint32_t f = 0; f < kFramesInFlight; ++f) {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = sizeof(JointUBO); bi.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VK_CHECK(vkCreateBuffer(gDevice, &bi, nullptr, &gJointBuf[f]));
        VkMemoryRequirements req{}; vkGetBufferMemoryRequirements(gDevice, gJointBuf[f], &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &gJointMem[f]));
        VK_CHECK(vkBindBufferMemory(gDevice, gJointBuf[f], gJointMem[f], 0));
        VK_CHECK(vkMapMemory(gDevice, gJointMem[f], 0, sizeof(JointUBO), 0, &gJointMapped[f]));
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorPool = gSkinPool; da.descriptorSetCount = 1; da.pSetLayouts = &gSkinSetLayout;
        VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &gJointSet[f]));
        VkDescriptorBufferInfo bd{gJointBuf[f], 0, sizeof(JointUBO)};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = gJointSet[f]; w.dstBinding = 0; w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w.pBufferInfo = &bd;
        vkUpdateDescriptorSets(gDevice, 1, &w, 0, nullptr);
    }

    // Base-color texture (set 1, binding 0): glTF material texture, or 2x2 white.
    {
        VkDescriptorSetLayoutBinding tb{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo tl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        tl.bindingCount = 1; tl.pBindings = &tb;
        VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &tl, nullptr, &gSkinTexSetLayout));
        if (!gGltf.texRgba.empty())
            createSampledImage(gGltf.texRgba, gGltf.texW, gGltf.texH, gSkinTexImg, gSkinTexMem, gSkinTexView, true); // sRGB diffuse
        else { std::vector<uint8_t> wpx(2*2*4, 255); createSampledImage(wpx, 2, 2, gSkinTexImg, gSkinTexMem, gSkinTexView, false); }
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorPool = gSkinPool; da.descriptorSetCount = 1; da.pSetLayouts = &gSkinTexSetLayout;
        VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &gSkinTexSet));
        VkDescriptorImageInfo ii{gAlbedoSampler, gSkinTexView, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = gSkinTexSet; w.dstBinding = 0; w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
        vkUpdateDescriptorSets(gDevice, 1, &w, 0, nullptr);
    }

    // Pipeline: skin.vert (joints UBO @ set0, texture @ set1) + skin.frag; push = mvp.
    VkDescriptorSetLayout skinSets[2] = { gSkinSetLayout, gSkinTexSetLayout };
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, 64};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = skinSets;
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gSkinLayout));

    VkShaderModule vert = loadShader("shaders/skin.vert.spv"), frag = loadShader("shaders/skin.frag.spv");
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   st[0].module = vert; st[0].pName = "main";
    st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = frag; st[1].pName = "main";
    VkVertexInputBindingDescription bind{0, sizeof(SkinVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription at[5]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(SkinVertex, pos)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(SkinVertex, nrm)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(SkinVertex, uv)},
        {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinVertex, w)},
        {4, 0, VK_FORMAT_R32G32B32A32_UINT,   offsetof(SkinVertex, j)},
    };
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 5; vin.pVertexAttributeDescriptions = at;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = gSamples;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{}; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2; gp.pStages = st;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = gSkinLayout; gp.renderPass = gRenderPass; gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gSkinPipeline));
    vkDestroyShaderModule(gDevice, vert, nullptr); vkDestroyShaderModule(gDevice, frag, nullptr);
    gSkinReady = true;
    std::printf("[info] skinning demo ready (%d bones, %u indices, MSAA %dx)\n", gBoneCount, gSkinIndexCount, int(gSamples));
}

// Procedurally pose the bone chain (a travelling sine bend) and write skin
// matrices (invBind * animWorld) into frame f's joint UBO. Safe after the
// per-frame fence wait (the UBO isn't in flight).
void updateSkinJoints(float t, uint32_t f) {
    if (!gSkinReady) return;
    JointUBO* uu = static_cast<JointUBO*>(gJointMapped[f]);
    if (gGltf.valid()) {
        // Sample the glTF animation: feet on the floor at the rig spot.
        float s  = gGltf.fitScale;
        float oy = gSkinSpot.y - gGltf.baseOffsetY * s;
        static std::vector<float> jm;
        jm.assign(size_t(gGltf.numJoints) * 16, 0.0f);
        gClipPlayer.request(gGltfAnim);
        gClipPlayer.update(std::max(0.0f,t-gPreviousAnimTime));
        gPreviousAnimTime=t;
        rme::gltfPoseBlend(gGltf,gClipPlayer.time,gClipPlayer.clip,
            gClipPlayer.targetTime,gClipPlayer.target,gClipPlayer.alpha(),
            jm.data(),s,gSkinSpot.x,oy,gSkinSpot.z);
        float I[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        for (uint32_t i = 0; i < kMaxBones; ++i)
            std::memcpy(uu->joints[i], (int(i) < gGltf.numJoints) ? &jm[size_t(i)*16] : I, 64);
        return;
    }
    Matrix spot = Matrix::CreateTranslation(gSkinSpot.x, gSkinSpot.y, gSkinSpot.z);
    std::vector<Matrix> world(gBoneCount);
    for (int i = 0; i < gBoneCount; ++i) {
        float theta = 0.55f * std::sin(t * 2.2f + i * 0.7f);          // wave down the chain
        Matrix local = Matrix::CreateRotationZ(theta);               // rotate at the joint
        if (i > 0) local = local * Matrix::CreateTranslation(0.0f, gSegLen, 0.0f);  // then offset from parent
        world[i] = (i == 0) ? (local * spot) : (local * world[i - 1]);
    }
    JointUBO* u = static_cast<JointUBO*>(gJointMapped[f]);
    Matrix I = Matrix::Identity;
    for (uint32_t i = 0; i < kMaxBones; ++i) {
        Matrix m = (int(i) < gBoneCount) ? (gBoneInvBind[i] * world[i]) : I;
        std::memcpy(u->joints[i], &m._11, 64);
    }
}

void destroySkinResources() {
    if (gSkinPipeline)   vkDestroyPipeline(gDevice, gSkinPipeline, nullptr);
    if (gSkinLayout)     vkDestroyPipelineLayout(gDevice, gSkinLayout, nullptr);
    if (gSkinSetLayout)  vkDestroyDescriptorSetLayout(gDevice, gSkinSetLayout, nullptr);
    if (gSkinTexSetLayout) vkDestroyDescriptorSetLayout(gDevice, gSkinTexSetLayout, nullptr);
    if (gSkinTexView)    vkDestroyImageView(gDevice, gSkinTexView, nullptr);
    if (gSkinTexImg)     vkDestroyImage(gDevice, gSkinTexImg, nullptr);
    if (gSkinTexMem)     vkFreeMemory(gDevice, gSkinTexMem, nullptr);
    if (gSkinPool)       vkDestroyDescriptorPool(gDevice, gSkinPool, nullptr);
    for (uint32_t f = 0; f < kFramesInFlight; ++f) {
        if (gJointMapped[f]) { vkUnmapMemory(gDevice, gJointMem[f]); gJointMapped[f] = nullptr; }
        if (gJointBuf[f]) vkDestroyBuffer(gDevice, gJointBuf[f], nullptr);
        if (gJointMem[f]) vkFreeMemory(gDevice, gJointMem[f], nullptr);
    }
    if (gSkinVB) vkDestroyBuffer(gDevice, gSkinVB, nullptr);
    if (gSkinVM) vkFreeMemory(gDevice, gSkinVM, nullptr);
    if (gSkinIB) vkDestroyBuffer(gDevice, gSkinIB, nullptr);
    if (gSkinIM) vkFreeMemory(gDevice, gSkinIM, nullptr);
    rme::gltfFree(gGltf);
    gSkinReady = false;
}
} // namespace rmevk
