// The scene is stored as the square root of exposed light, so the reflection is
// added as the difference it makes there. Blending adds it to every sample.
#version 460
#extension GL_EXT_samplerless_texture_functions : require
layout(set = 0, binding = 0) uniform texture2D Scene;
layout(set = 0, binding = 1) uniform texture2D Reflection;
layout(push_constant) uniform Constants { float exposure; };
layout(location = 0) out vec4 colour;
void main()
{
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const vec3 scene = texelFetch(Scene, pixel, 0).rgb, light = texelFetch(Reflection, pixel, 0).rgb * exposure;
    colour = vec4(sqrt(scene * scene + light) - scene, 0);
}
