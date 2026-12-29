// Reflections of cars and roads. The surface under a pixel is found with a short
// ray around the drawn depth, so no other pass has to record it. The strength of
// a reflection is what the game's shaders give their cube map or planar texture.
#include "ray_scene.glsl"
layout(local_size_x = 8, local_size_y = 8) in;
#ifdef MULTISAMPLED
layout(set = 0, binding = 2) uniform texture2DMS Depth;
const vec2 SampleOffset[4] = vec2[](vec2(0.5), vec2(0.75), vec2(0.375, 0.125), vec2(0.5625, 0.3125)); // sample 0 of 1, 2, 4 and 8
#else
layout(set = 0, binding = 2) uniform texture2D Depth;
#endif
layout(set = 0, binding = 3, rgba16f) uniform writeonly image2D Reflection;
layout(push_constant) uniform Constants { uvec2 frameAddress; uint samplesLog2; };

void main()
{
    Frame frame = Frame(frameAddress);
    const ivec2 pixel = ivec2(gl_GlobalInvocationID.xy); const vec2 size = vec2(imageSize(Reflection));
    if (any(greaterThanEqual(pixel, imageSize(Reflection)))) return;
#ifdef MULTISAMPLED
    const vec2 centre = vec2(pixel) + SampleOffset[samplesLog2];
#else
    const vec2 centre = vec2(pixel) + 0.5;
#endif
    const float depth = texelFetch(Depth, pixel, 0).r;
    vec4 result = vec4(0);
    if (depth > 0 && depth < 1)
    {
        const vec2 clip = centre / size * 2 - 1;
        const vec4 position = frame.clipToWorld * vec4(clip.x, -clip.y, depth, 1);
        const vec3 at = position.xyz / position.w, view = at - frame.eye.xyz; const float away = length(view); const vec3 direction = view / away;
        float hit; uint index, triangle; vec2 barycentrics; mat3 turn;
        const float margin = 0.02 + away * 0.002;
        bool found = Trace(frame, frame.eye.xyz, max(away - margin, 0), direction, away + margin, 0xff, hit, index, triangle, barycentrics, turn);
        // a dented panel is drawn away from the undamaged shape
        if (!found) found = Trace(frame, frame.eye.xyz, max(away - 0.3, 0), direction, away + 0.3, 0xff, hit, index, triangle, barycentrics, turn);
        if (found)
        {
            const Surface s = Describe(Records(frame.records).values[index], triangle, barycentrics, turn);
            const Record r = s.record; const float width = away * frame.pixelAngle;
            vec3 normal = dot(s.normal, direction) > 0 && dot(s.geometric, direction) * dot(s.normal, s.geometric) > 0 ? -s.normal : s.normal;
            float strength = 0;
            if (r.kind == Road && r.material != 0)
            {
                vec3 rough = normal;
                if (r.bump != 0) rough = normalize(Sample(r.bump, s.coordinates, s.texels, width).xzy - 0.5);
                const float specular = max(0, Sample(r.material, s.coordinates, s.texels, width).r + frame.road.x);
                const float flatness = clamp((rough.y - 0.85) / 0.15, 0, 1);
                strength = frame.road.y * flatness * flatness * specular;
                if (r.bump != 0) normal = normalize(normal + vec3(rough.x, 0, rough.z) * 0.03 * frame.road.z);
            }
            else if (r.kind >= Vehicle)
            {
                const float facing = clamp(dot(normal, -direction), 0, 1), occlusion = 2 * s.colour.x;
                strength = r.kind == Paint && r.paint != 0 ? textureLod(sampler2D(Textures[nonuniformEXT(r.paint)], Repeat), vec2(facing, 0), 0).a : mix(r.reflectivity.y, r.reflectivity.x, facing);
                strength *= (clamp(facing * 10, 0, 1) * 0.9 + 0.1) * occlusion;
                if (r.kind == Glass && r.albedo != 0) strength *= 1 - 0.9 * clamp(4 * Sample(r.albedo, s.coordinates, s.texels, width).a, 0, 1); // the painted border
            }
            if (strength > 0.002)
            {
                const vec3 mirrored = reflect(direction, normal);
                // A bent surface spreads the pixel's rays: the normal turns across its footprint, the ray by twice that.
                const float spread = frame.pixelAngle + 2 * s.bend * width / max(abs(dot(normal, direction)), 0.05);
                float reach; vec3 seen;
                if (Trace(frame, at + normal * (0.01 + away * 0.0005), 0.0, mirrored, 2000, 1, reach, index, triangle, barycentrics, turn))
                {
                    const Surface other = Describe(Records(frame.records).values[index], triangle, barycentrics, turn);
                    seen = Colour(frame, other, width + reach * spread, abs(dot(other.normal, mirrored)));
                    seen = mix(frame.fog.rgb, seen, clamp(exp(-reach * frame.fog.w), 0, 1));
                }
                else { const vec3 sky = textureLod(samplerCube(Environment, Repeat), mirrored, log2(max(spread * textureSize(Environment, 0).x / 1.5708, 1))).rgb; seen = sky * sky * frame.exposure.y; }
                result = vec4(seen * strength * clamp(exp(-away * frame.fog.w), 0, 1), 1);
            }
        }
    }
    imageStore(Reflection, pixel, result);
}
