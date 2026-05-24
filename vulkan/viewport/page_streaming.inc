// ============================================================================
// page_streaming.inc  -- CORE / MOAT (private repo only).
// DPA-driven Page/Slice/Cluster streaming residency with real disk I/O and a
// fence-safe slot pool. Textually included into vk_viewport.cpp (same TU) so it
// shares the viewport state. A public/open viewer build replaces this with a stub.
// See ARCHITECTURE.md (open/core boundary).
// ============================================================================
std::string pagePath(int i) {
    char buf[64]; std::snprintf(buf, sizeof(buf), "out/pages/page_%02d.rmp", i);
    return buf;
}

// Disk format: [u32 vc][u32 ic][Vertex*vc][u32*ic].
void writePageFile(const std::string& path, const rme::Mesh& m) {
    std::ofstream f(path, std::ios::binary);
    uint32_t vc = uint32_t(m.vertices.size());
    uint32_t ic = uint32_t(m.triangles.size() * 3);
    f.write(reinterpret_cast<const char*>(&vc), 4);
    f.write(reinterpret_cast<const char*>(&ic), 4);
    f.write(reinterpret_cast<const char*>(m.vertices.data()), std::streamsize(vc * sizeof(rme::Vertex)));
    for (const auto& t : m.triangles) {
        f.write(reinterpret_cast<const char*>(&t.a), 4);
        f.write(reinterpret_cast<const char*>(&t.b), 4);
        f.write(reinterpret_cast<const char*>(&t.c), 4);
    }
}

// Runs on a background thread (pure file I/O, touches no GPU / globals).
PageData readPageFile(std::string path) {
    PageData d;
    std::ifstream f(path, std::ios::binary);
    if (!f) return d;
    uint32_t vc = 0, ic = 0;
    f.read(reinterpret_cast<char*>(&vc), 4);
    f.read(reinterpret_cast<char*>(&ic), 4);
    d.verts.resize(vc); f.read(reinterpret_cast<char*>(d.verts.data()), std::streamsize(vc * sizeof(rme::Vertex)));
    d.idx.resize(ic);   f.read(reinterpret_cast<char*>(d.idx.data()),   std::streamsize(ic * 4));
    return d;
}

void writePageFiles() {
    std::filesystem::create_directories("out/pages");
    for (int i = 0; i < kPageCount; ++i) {
        // Vary subdivision so pages differ in shape AND file size (real chunks).
        rme::Mesh m = rme::makeFacetedCoreMesh(8 + (i % 4), 16 + (i % 6) * 2);
        writePageFile(pagePath(i), m);
    }
    std::printf("[info] wrote %d page files to out/pages/\n", kPageCount);
}

void createPageSlots() {
    gSlots.resize(kPageSlotMax);
    gFreeSlots.clear();
    for (int i = 0; i < kPageSlotMax; ++i) {
        PageSlot& s = gSlots[size_t(i)];
        auto mk = [&](VkDeviceSize sz, VkBufferUsageFlags usage, VkBuffer& b, VkDeviceMemory& mem, void*& map) {
            VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bi.size = sz; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VK_CHECK(vkCreateBuffer(gDevice, &bi, nullptr, &b));
            VkMemoryRequirements req{}; vkGetBufferMemoryRequirements(gDevice, b, &req);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &mem));
            VK_CHECK(vkBindBufferMemory(gDevice, b, mem, 0));
            VK_CHECK(vkMapMemory(gDevice, mem, 0, sz, 0, &map));   // persistently mapped
        };
        mk(kSlotVBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, s.vbuf, s.vmem, s.vmap);
        mk(kSlotIBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,  s.ibuf, s.imem, s.imap);
        gFreeSlots.push_back(i);
    }
    std::printf("[info] residency pool: %d slots (VRAM budget)\n", kPageSlotMax);
}

void destroyPageSlots() {
    for (auto& s : gSlots) {
        if (s.vbuf) vkDestroyBuffer(gDevice, s.vbuf, nullptr);
        if (s.vmem) vkFreeMemory(gDevice, s.vmem, nullptr);
        if (s.ibuf) vkDestroyBuffer(gDevice, s.ibuf, nullptr);
        if (s.imem) vkFreeMemory(gDevice, s.imem, nullptr);
    }
    gSlots.clear();
}

void initPages() {
    gPages.clear();
    gPages.resize(kPageCount);
    float off = (kPageGridN - 1) * 0.5f * kPageSpacing;
    int idx = 0;
    for (int z = 0; z < kPageGridN; ++z) {
        for (int x = 0; x < kPageGridN; ++x) {
            gPages[size_t(idx)].pos   = { x * kPageSpacing - off, 0.0f, z * kPageSpacing - off };
            gPages[size_t(idx)].phase = float(idx) * 0.7f;
            ++idx;
        }
    }
}

// DPA in action with real disk I/O + a fence-safe residency pool:
//   distance -> dilution -> rank -> budget; load = async disk read -> slot upload;
//   evict = return slot to a pending-free list that drains after frames-in-flight.
void updatePageStreaming(float dt, rme::Vec3 eye) {
    using rme::RMEResidencyState;

    // 0. Drain pending slot frees that are now past the safe-release frame.
    for (size_t k = 0; k < gPendingFree.size();) {
        if (gFrame >= gPendingFree[k].safeFrame) {
            gFreeSlots.push_back(gPendingFree[k].slot);
            gPendingFree[k] = gPendingFree.back(); gPendingFree.pop_back();
        } else ++k;
    }

    // 1. Contribution + ranking; top kPageBudget are wanted resident.
    for (auto& p : gPages) {
        rme::Vec3 d = p.pos - eye;
        float dist2 = std::max(0.25f, d.x*d.x + d.y*d.y + d.z*d.z);
        p.dilution = 1.0f / dist2;
    }
    std::vector<int> order(gPages.size());
    for (int i = 0; i < int(gPages.size()); ++i) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](int a, int b){ return gPages[a].dilution > gPages[b].dilution; });
    std::vector<bool> wanted(gPages.size(), false);
    for (int i = 0; i < kPageBudget && i < int(order.size()); ++i) wanted[order[i]] = true;

    gResidentCount = 0; gStreamingCount = 0;
    for (int i = 0; i < int(gPages.size()); ++i) {
        Page& p = gPages[size_t(i)];
        if (wanted[i]) {
            // Kick off an async disk read when first wanted.
            if (p.state == RMEResidencyState::NotResident && !p.loading) {
                p.loading = true;
                p.state   = RMEResidencyState::Streaming;
                p.future  = std::async(std::launch::async, readPageFile, pagePath(i)).share();
            }
            // When the read finishes and a slot is free, upload to GPU -> Resident.
            if (p.loading && p.future.valid() &&
                p.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                if (!gFreeSlots.empty()) {
                    const PageData& pd = p.future.get();
                    int slot = gFreeSlots.back(); gFreeSlots.pop_back();
                    PageSlot& s = gSlots[size_t(slot)];
                    std::memcpy(s.vmap, pd.verts.data(), pd.verts.size() * sizeof(rme::Vertex));
                    std::memcpy(s.imap, pd.idx.data(),   pd.idx.size() * 4);
                    s.indexCount = uint32_t(pd.idx.size());
                    p.slot = slot; p.loading = false;
                    p.state = RMEResidencyState::Resident; p.fade = 0.0f;
                    gBytesLoaded += pd.verts.size() * sizeof(rme::Vertex) + pd.idx.size() * 4;
                    ++gDiskReads;
                }
            }
            if (p.state == RMEResidencyState::Resident)
                p.fade = std::min(1.0f, p.fade + dt / kStreamSecs);   // cosmetic fade-in
        } else {
            // Evict: release the slot via the fence-safe pending list.
            if (p.state == RMEResidencyState::Resident || p.state == RMEResidencyState::Streaming) {
                if (p.slot >= 0) {
                    gPendingFree.push_back({p.slot, gFrame + uint64_t(kFramesInFlight) + 1});
                    p.slot = -1;
                }
                p.loading = false; p.future = {};
                p.state = RMEResidencyState::NotResident; p.fade = 0.0f;
            }
        }
        if (p.state == RMEResidencyState::Resident)  ++gResidentCount;
        if (p.state == RMEResidencyState::Streaming) ++gStreamingCount;
    }
}
