// What a ray hit: the game's own vertices, textures and baked light.
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_scalar_block_layout : require

const uint World = 0, Road = 1, Vehicle = 2, Paint = 3, Glass = 4; // Display::S_RayMaterial::E_Kind
const uint Cut = 1, VertexLight = 2, ColourSwapped = 4, HalfPosition = 8, FloatCoordinates = 16, None = 255;
struct Record // S_Record in VulkanRayWorld.cpp
{
    uvec2 vertices, indices;
    uint stride, normal, coordinates, colour;        // offsets from the position; None if absent
    uint kind, flags, albedo, material, lightmap, bump, paint, unused;
    vec2 lightmapOffset, reflectivity;               // reflectivity: edge on x, facing y
    vec4 ambient[3];
};
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Records { Record values[]; };
layout(buffer_reference, scalar, buffer_reference_align = 4) readonly buffer Words { uint values[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Frame // S_Frame in VulkanRayWorld.cpp
{
    mat4 clipToWorld; vec4 eye, light, emissive, fog, exposure, road;  // fog: colour and density; road: brightness, contrast, smoothness
    uvec2 scene, records; float pixelAngle; uint environment;
};
layout(set = 0, binding = 0) uniform sampler Repeat;
layout(set = 0, binding = 1) uniform textureCube Environment;
layout(set = 1, binding = 0) uniform texture2D Textures[];

struct Surface { Record record; vec3 normal, geometric, tangentNormal; vec2 coordinates, lightmap; vec4 colour; float texels, bend; }; // texels: texture lengths per metre; bend: how far the normal turns per metre

uint Word(uvec2 address, uint offset) { return Words(address).values[offset >> 2]; } // vertex data is aligned to 4 bytes
vec3 Position(Record r, uint vertex)
{
    const uint at = vertex * r.stride;
    if ((r.flags & HalfPosition) != 0) return vec3(unpackHalf2x16(Word(r.vertices, at)), unpackHalf2x16(Word(r.vertices, at + 4)).x);
    return uintBitsToFloat(uvec3(Word(r.vertices, at), Word(r.vertices, at + 4), Word(r.vertices, at + 8)));
}
vec4 Coordinates(Record r, uint vertex)
{
    if (r.coordinates == None) return vec4(0);
    const uint at = vertex * r.stride + r.coordinates;
    if ((r.flags & FloatCoordinates) != 0) return vec4(uintBitsToFloat(uvec2(Word(r.vertices, at), Word(r.vertices, at + 4))), 0, 0);
    return vec4(unpackHalf2x16(Word(r.vertices, at)), unpackHalf2x16(Word(r.vertices, at + 4)));
}
uvec3 Corners(Record r, uint triangle) { return uvec3(Words(r.indices).values[triangle * 3], Words(r.indices).values[triangle * 3 + 1], Words(r.indices).values[triangle * 3 + 2]); }
vec4 Sample(uint slot, vec2 coordinates, float texels, float width)
{
    const vec2 size = vec2(textureSize(Textures[nonuniformEXT(slot)], 0));
    return textureLod(sampler2D(Textures[nonuniformEXT(slot)], Repeat), coordinates, log2(max(texels * sqrt(size.x * size.y) * width, 1e-6)));
}

// width: of the ray's footprint where it hits
bool Passes(Record r, uint triangle, vec2 barycentrics)
{
    if ((r.flags & Cut) == 0 || r.albedo == 0) return true;
    const uvec3 corner = Corners(r, triangle);
    const vec3 weight = vec3(1 - barycentrics.x - barycentrics.y, barycentrics);
    const vec2 at = Coordinates(r, corner.x).xy * weight.x + Coordinates(r, corner.y).xy * weight.y + Coordinates(r, corner.z).xy * weight.z;
    return textureLod(sampler2D(Textures[nonuniformEXT(r.albedo)], Repeat), at, 0).a >= 0.5;
}

bool Trace(Frame frame, vec3 origin, float nearest, vec3 direction, float farthest, uint mask, out float distance, out uint record, out uint triangle, out vec2 barycentrics, out mat3 turn)
{
    rayQueryEXT query;
    rayQueryInitializeEXT(query, accelerationStructureEXT(frame.scene), gl_RayFlagsNoneEXT, mask, origin, nearest, direction, farthest);
    while (rayQueryProceedEXT(query))
    {
        const uint candidate = rayQueryGetIntersectionInstanceCustomIndexEXT(query, false) + rayQueryGetIntersectionGeometryIndexEXT(query, false);
        if (Passes(Records(frame.records).values[candidate], rayQueryGetIntersectionPrimitiveIndexEXT(query, false), rayQueryGetIntersectionBarycentricsEXT(query, false)))
            rayQueryConfirmIntersectionEXT(query);
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT) return false;
    distance = rayQueryGetIntersectionTEXT(query, true);
    record = rayQueryGetIntersectionInstanceCustomIndexEXT(query, true) + rayQueryGetIntersectionGeometryIndexEXT(query, true);
    triangle = rayQueryGetIntersectionPrimitiveIndexEXT(query, true); barycentrics = rayQueryGetIntersectionBarycentricsEXT(query, true);
    turn = mat3(rayQueryGetIntersectionObjectToWorldEXT(query, true));
    return true;
}

vec4 Unpack(Record r, uint offset, uvec3 corner, vec3 weight)
{
    return unpackUnorm4x8(Word(r.vertices, corner.x * r.stride + offset)) * weight.x + unpackUnorm4x8(Word(r.vertices, corner.y * r.stride + offset)) * weight.y +
        unpackUnorm4x8(Word(r.vertices, corner.z * r.stride + offset)) * weight.z;
}
Surface Describe(Record r, uint triangle, vec2 barycentrics, mat3 turn)
{
    Surface s; s.record = r;
    const uvec3 corner = Corners(r, triangle); const vec3 weight = vec3(1 - barycentrics.x - barycentrics.y, barycentrics);
    const vec3 a = Position(r, corner.x), across = turn * (Position(r, corner.y) - a), along = turn * (Position(r, corner.z) - a), area = cross(across, along);
    const vec4 ta = Coordinates(r, corner.x), tb = Coordinates(r, corner.y), tc = Coordinates(r, corner.z), at = ta * weight.x + tb * weight.y + tc * weight.z;
    s.coordinates = at.xy; s.lightmap = at.zw + r.lightmapOffset;
    const vec2 u = tb.xy - ta.xy, v = tc.xy - ta.xy;
    s.texels = sqrt(abs(u.x * v.y - u.y * v.x) / max(length(area), 1e-12));
    s.geometric = normalize(area);
    s.normal = r.normal == None ? s.geometric : normalize(turn * (Unpack(r, r.normal, corner, weight).xyz * 2 - 1));
    s.bend = 0;
    if (r.normal != None)
    {
        const vec3 na = Unpack(r, r.normal, corner, vec3(1, 0, 0)).xyz, nb = Unpack(r, r.normal, corner, vec3(0, 1, 0)).xyz, nc = Unpack(r, r.normal, corner, vec3(0, 0, 1)).xyz;
        s.bend = 2 * max(length(nb - na) / max(length(across), 1e-6), length(nc - na) / max(length(along), 1e-6));
    }
    s.colour = r.colour == None ? vec4(1) : Unpack(r, r.colour, corner, weight);
    if ((r.flags & ColourSwapped) != 0) s.colour = s.colour.bgra;
    return s;
}

// Baked light as Shaders/Lighting/NightLighting.h reads it, or the ambient of a car (veh_*).
vec3 Light(Frame frame, Surface s, float width)
{
    const Record r = s.record;
    if (r.kind >= Vehicle)
    {
        const vec4 open = vec4(s.colour.x, s.colour.yzw * 2 - 1);
        return clamp(vec3(dot(r.ambient[0], open), dot(r.ambient[1], open), dot(r.ambient[2], open)), 0, 1) * frame.light.rgb;
    }
    vec3 light = vec3(1);
    if (r.lightmap != 0) { const vec4 baked = textureLod(sampler2D(Textures[nonuniformEXT(r.lightmap)], Repeat), s.lightmap, 0); light = baked.rgb * baked.a; light *= light; }
    else light = max(vec3(dot(r.ambient[0], vec4(s.normal, 1)), dot(r.ambient[1], vec4(s.normal, 1)), dot(r.ambient[2], vec4(s.normal, 1))), 0);
    return (r.flags & VertexLight) != 0 ? light * s.colour.rgb * s.colour.rgb : light;
}
vec3 Colour(Frame frame, Surface s, float width, float facing)
{
    const Record r = s.record;
    vec3 albedo = vec3(0.5), glow = vec3(0);
    const vec4 base = r.albedo != 0 ? Sample(r.albedo, s.coordinates, s.texels, width) : vec4(albedo, 0);
    albedo = base.rgb;
    if (r.kind == Paint && r.paint != 0) albedo = mix(textureLod(sampler2D(Textures[nonuniformEXT(r.paint)], Repeat), vec2(facing, 0), 0).rgb, base.rgb, base.a);
    if (r.kind == World && r.material != 0) glow = Sample(r.material, s.coordinates, s.texels, width).g * albedo * frame.emissive.rgb;
    return albedo * Light(frame, s, width) + glow;
}
