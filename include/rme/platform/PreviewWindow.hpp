#pragma once
#include "rme/platform/OrbitCamera.hpp"
#include "rme/input/ActionInput.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <array>
#include <optional>
#include <vector>
// Windows message types stay out of the public header.
namespace rme::preview {
struct SelectionEvent {
  enum class Kind { Point, Rectangle, Place, Press, Drag };
  Kind kind;
  std::array<float, 4> rect;
  bool additive = false;
};
class Window {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  Window(rhi::RenderDevice &, void *mainWindow, OrbitCamera &, Options,
         const std::string &shaderDirectory, bool hidden = false);
  ~Window();
  Window(const Window &) = delete;
  Window &operator=(const Window &) = delete;
  void updateKeys(float dt);
  const InputState& actions() const;
  void editorTools(bool enabled, bool place = false);
  void objectDrag(bool enabled);
  std::vector<SelectionEvent> takeSelections();
  std::optional<std::array<float, 4>> selectionRectangle() const;
  bool focused() const;
  void toggle();
  const input::GamepadState &gamepadState() const;
  void setGameplayControls(bool enabled);
  // After main endFrame: sample the engine's final LDR image using the same
  // GPU/queue.
  void present(rhi::Texture, unsigned sourceWidth, unsigned sourceHeight);
  void report() const;
};
} // namespace rme::preview
