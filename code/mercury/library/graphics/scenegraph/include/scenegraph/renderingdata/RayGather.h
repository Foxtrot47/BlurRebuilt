#ifndef SCENE_GRAPH_RAYGATHER_H
#define SCENE_GRAPH_RAYGATHER_H

namespace SceneGraph
{

class C_SceneGraph;
class C_View;

// [Blur2PC][Vulkan] Hands the solid geometry of the whole scene, in view or not, to
// Display::RayScene(). Once a frame on the render thread, after the matrices of the
// frame are set. The view decides which pieces show and their detail by distance.
void UpdateRayScene(const C_SceneGraph& sceneGraph, const C_View& view);

} // namespace SceneGraph

#endif // SCENE_GRAPH_RAYGATHER_H
