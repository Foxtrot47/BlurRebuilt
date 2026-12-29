#ifndef DISPLAY_DEVICE_RAY_SCENE_H
#define DISPLAY_DEVICE_RAY_SCENE_H

// [Blur2PC][Vulkan] What ray tracing needs from the engine: shapes in the game's
// own buffers, and where each is placed this frame. Free of Vulkan headers.
#include <d3d11.h>

namespace Display {

struct S_RayPiece
{
    ID3D11Buffer* vertices; UINT vertexOffset, stride, vertexCount; DXGI_FORMAT format; // of the position at vertexOffset
    ID3D11Buffer* indices; UINT firstIndex, indexCount;
    bool wide, strip; // 32-bit indices; triangle strip rather than list
    bool opaque;      // false where a texture cuts holes
};
struct S_RayPlacement { UINT mesh; float transform[3][4]; UINT id; }; // transform: rows, applied to column vectors
struct S_RayCamera { float worldToClip[16], eye[3]; }; // rows, for row vectors, as the engine's matrices

class I_RayScene
{
public:
    virtual ~I_RayScene() {}
    // The mesh keeps its buffers alive, and goes away once nothing else does.
    virtual UINT AddMesh(const S_RayPiece* pieces, UINT count) = 0;
    virtual void RemoveMesh(UINT mesh) = 0;
    virtual bool Contains(UINT mesh) const = 0;
    virtual void Update(const S_RayPlacement* placements, UINT count) = 0; // render thread, once a frame

    // BLUR_RAY_VIEW=1 shows the scene as rays see it, 2 where that differs from
    // the depth the game drew, with the share of pixels in the log. No multisampling.
    virtual bool Viewing() const = 0;
    virtual void View(ID3D11Texture2D* depth, const S_RayCamera& camera) = 0;
    virtual void Show(ID3D11Texture2D* target) = 0; // over the finished picture
};

I_RayScene* RayScene(); // null without ray tracing
void SetRayScene(I_RayScene* scene); // takes ownership; deletes the previous one

}

#endif
