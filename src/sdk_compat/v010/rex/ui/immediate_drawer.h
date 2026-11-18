// Port stand-in (rexglue 0.11 port): rexglue v0.10's immediate drawer and its
// textures, for the launcher's and the native view's code. Since Milestone D
// band3::ui::TextureDrawer() (src/sdk_compat/ui_host.h) makes its textures as
// ImGui user textures, drawn through TextureRef; the drawing calls (the native
// view's) do nothing until Milestone C. See src/sdk_compat/v010/README.md.
#pragma once

#include <cstdint>
#include <memory>

#include <imgui.h>

namespace rex::ui {

class ImmediateTexture;

// how ImGui draws `texture` (AddImage, Image); an empty reference for null
ImTextureRef TextureRef(const ImmediateTexture* texture);

class Presenter;
class UIDrawContext;

enum class ImmediateTextureFilter {
  kNearest,
  kLinear,
};

class ImmediateTexture {
 public:
  virtual ~ImmediateTexture() = default;
  uint32_t width;
  uint32_t height;

 protected:
  ImmediateTexture(uint32_t w, uint32_t h) : width(w), height(h) {}
};

enum class ImmediatePrimitiveType {
  kLines,
  kTriangles,
};

struct ImmediateVertex {
  float x, y;
  float u, v;
  uint32_t color;
};

struct ImmediateDrawBatch {
  const ImmediateVertex* vertices = nullptr;
  int vertex_count = 0;
  const uint16_t* indices = nullptr;
  int index_count = 0;
};

struct ImmediateDraw {
  ImmediatePrimitiveType primitive_type = ImmediatePrimitiveType::kTriangles;
  int count = 0;
  int index_offset = 0;
  int base_vertex = 0;
  ImmediateTexture* texture = nullptr;
  bool scissor = false;
  float scissor_left = 0.0f;
  float scissor_top = 0.0f;
  float scissor_right = 0.0f;
  float scissor_bottom = 0.0f;
};

class ImmediateDrawer {
 public:
  ImmediateDrawer(const ImmediateDrawer&) = delete;
  ImmediateDrawer& operator=(const ImmediateDrawer&) = delete;
  virtual ~ImmediateDrawer() = default;

  virtual std::unique_ptr<ImmediateTexture> CreateTexture(uint32_t width, uint32_t height,
                                                          ImmediateTextureFilter filter,
                                                          bool is_repeated,
                                                          const uint8_t* data) = 0;
  virtual void Begin(UIDrawContext&, float, float) {}
  virtual void BeginDrawBatch(const ImmediateDrawBatch& batch) = 0;
  virtual void Draw(const ImmediateDraw& draw) = 0;
  virtual void EndDrawBatch() = 0;
  virtual void End() {}

 protected:
  ImmediateDrawer() = default;
};

}  // namespace rex::ui
