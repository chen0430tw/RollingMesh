// ============================================================================
// viewer_moat_stub.cpp  -- OPEN build stub (Apache-2.0).
//
// The public / open-source viewer links this INSTEAD of viewer_moat.cpp. It
// provides no-op definitions for the eight rmevk:: moat entry points declared in
// vk_engine.hpp, so the open renderer (vk_viewport.cpp) links without any of the
// proprietary MVDG / DPA / page-streaming source. The moat runtime toggles
// (P pages, M MVDG) default off and these no-ops keep them inert.
// See ARCHITECTURE.md.
// ============================================================================
#include "vk_engine.hpp"

namespace rmevk {

void writePageFiles()                                        {}
void createPageSlots()                                       {}
void destroyPageSlots()                                      {}
void initPages()                                             {}
void updatePageStreaming(float /*dt*/, rme::Vec3 /*eye*/)    {}
void updateMvdg(int /*f*/)                                   {}
void computeMvdgBBox(const Matrix& /*model*/, const rme::Camera& /*cam*/) {}
void computeConeCull(const Matrix& /*model*/, rme::Vec3 /*eye*/)         {}

} // namespace rmevk
