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
    enum : BYTE { None = 255 };
    BYTE normal, coordinates, colour; // offsets of other vertex data from the position; None if absent
    bool floatCoordinates, colourSwapped; // rather than half floats; BGRA rather than RGBA
};
// How a piece looks. Textures are slots from I_RayScene::Texture.
struct S_RayMaterial
{
    enum E_Kind { World, Road, Vehicle, Paint, Glass };
    enum E_Flags { Cut = 1, VertexLight = 2 };
    UINT kind, flags, albedo, material, lightmap, bump, paint, unused; // material: the map with specular and glow
    float lightmapOffset[2], reflectivity[2], ambient[3][4];
};
struct S_RayPlacement { UINT mesh; float transform[3][4]; const S_RayMaterial* materials; bool solid; }; // transform: rows, applied to column vectors. A material per piece. solid: not glass
struct S_RayLook // this frame's shared shader values
{
    float light[4], emissive[4], fog[4], exposure[2], road[3]; // fog: colour and density. exposure: and its inverse. road: brightness, contrast, smoothness
    ID3D11Resource* environment;                               // the cube map cars reflect; rays that leave the scene read it
};
struct S_RayCamera { float worldToClip[16], eye[3]; }; // rows, for row vectors, as the engine's matrices

class I_RayScene
{
public:
    virtual ~I_RayScene() {}
    // The mesh keeps its buffers alive, and goes away once nothing else does.
    virtual UINT AddMesh(const S_RayPiece* pieces, UINT count) = 0;
    virtual void RemoveMesh(UINT mesh) = 0;
    virtual bool Contains(UINT mesh) const = 0;
    // Slot of a texture, which stays alive with it; 0 for null. colour: stored with the sRGB curve. Slots go away with their texture:
    // when Dropped changes, ask again.
    virtual UINT Texture(ID3D11Resource* texture, bool colour) = 0;
    virtual UINT Dropped() const = 0;
    virtual void Update(const S_RayPlacement* placements, UINT count) = 0; // render thread, once a frame

    // BLUR_RAY_REFLECTIONS=1: cars and roads reflect the scene instead of their cube map and planar texture.
    // 2 shows only what that adds.
    virtual bool Reflecting() const = 0;
    // Traces from the depth just drawn, then adds the light to target; scene is target's resolved picture.
    virtual void Reflect(ID3D11Texture2D* depth, ID3D11Texture2D* scene, ID3D11Texture2D* target, const S_RayCamera& camera, const S_RayLook& look) = 0;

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
