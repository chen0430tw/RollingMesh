// ============================================================================
// viewer_moat.cpp  -- CORE / MOAT translation unit (private repo only).
//
// Compiled separately from the open renderer (vk_viewport.cpp). Holds RME's
// proprietary real-time visualizers:
//   - DPA Page/Slice/Cluster streaming residency  (page_streaming.inc)
//   - MVDG dilution overlay + cone-cull compute    (moat_viewer.inc)
//
// A public / open-source viewer build OMITS this file from the link and provides
// a stub for the rmevk:: entry points declared in vk_engine.hpp. See ARCHITECTURE.md.
// ============================================================================
#include "vk_engine.hpp"

namespace rmevk {

#include "viewport/page_streaming.inc"
#include "viewport/moat_viewer.inc"

} // namespace rmevk
