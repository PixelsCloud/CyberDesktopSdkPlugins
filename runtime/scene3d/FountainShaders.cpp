#include "runtime/scene3d/FountainShaders.h"

namespace cd::scene3d {
namespace {
constexpr char kSource[] = R"hlsl(
cbuffer FountainFrame {
    float4x4 viewProjection;
    float4 eyeTime;
    float4 cameraRight;
    float4 cameraUp;
    float4 parameters; // light theme, colored lights, reflection pass, mode
    float4 viewport;
    float4 waterTint;
    float4 rhythm; // onset pulse, bass, middle, high
    float4 nozzles[27];
    float4 lampColors[27];
    float4 nozzleDirections[27];
};
Texture2D reflectionImage;
SamplerState reflectionImage_sampler;
static const float PI = 3.14159265359;
static const float WATER = 0.135;
struct Output {
    float4 position : SV_POSITION;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 color : COLOR0;
    float2 uv : TEXCOORD2;
    float material : TEXCOORD3;
};
float hash(float x) { return frac(sin(x * 127.1 + 311.7) * 43758.5453); }
float3 encode(float3 c) {
    c = max(c, 0);
    c = c / (1 + c * .35);
    return saturate(lerp(c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - .055, step(.0031308, c)));
}
float3 projectPoint(float3 p) {
    if (parameters.z > .5) p.y = 2 * WATER - p.y;
    return p;
}
Output outputVertex(float3 p, float3 n, float4 c, float2 uv, float material) {
    Output o;
    o.world = p;
    o.position = mul(viewProjection, float4(projectPoint(p), 1));
    o.normal = n;
    o.color = c;
    o.uv = uv;
    o.material = material;
    return o;
}
uint cornerIndex(uint i) {
    uint corners[6] = {0, 1, 2, 0, 2, 3};
    return corners[i % 6];
}
Output basinVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    uint segments = instance < 4 ? 160 : 24;
    uint edge = vertex / 6;
    uint corner = cornerIndex(vertex);
    float a = 2 * PI * (edge + (corner == 1 || corner == 2 ? 1 : 0)) / segments;
    float2 direction = float2(cos(a), sin(a));
    bool upper = corner >= 2;
    float radius = 1.36;
    float y = upper ? .15 : .005;
    float3 normal = float3(direction.x, 0, direction.y);
    float3 origin = 0;
    float material = 0;
    if (instance == 1) {
        radius = upper ? 1.315 : 1.36;
        y = upper ? .153 : .15;
        normal = normalize(float3(direction.x * .6, 1, direction.y * .6));
        material = 1;
    } else if (instance == 2) {
        radius = 1.315;
        y = upper ? .153 : .03;
        normal = -normal;
    } else if (instance == 3) {
        radius = upper ? 0 : 1.315;
        y = .032;
        normal = float3(0, 1, 0);
    } else if (instance >= 4) {
        uint nozzle = instance - 4;
        float3 axis = normalize(nozzleDirections[nozzle].xyz);
        float3 side = normalize(cross(axis, abs(axis.y) > .95 ? float3(1,0,0) : float3(0,1,0)));
        float3 radial = side * direction.x + cross(axis, side) * direction.y;
        float height = upper ? .035 : 0;
        radius = (upper ? .023 : .038) * nozzles[nozzle].w;
        float3 base = nozzles[nozzle].xyz - axis * .035;
        return outputVertex(base + axis * height + radial * radius, radial, 1, direction, 1);
    }
    return outputVertex(origin + float3(direction.x * radius, y, direction.y * radius), normal,
                        float4(1, 1, 1, 1), direction, material);
}
Output waterVS(uint vertex : SV_VertexID) {
    uint sector = vertex / 3;
    uint corner = vertex % 3;
    float a = 2 * PI * (sector + (corner == 2 ? 1 : 0)) / 160;
    float r = corner == 0 ? 0 : 1.316;
    float3 p = float3(cos(a) * r, WATER, sin(a) * r);
    return outputVertex(p, float3(0, 1, 0), 1, p.xz, 0);
}
Output tubeVS(float4 first : ATTRIB0, float4 second : ATTRIB1, float4 color : ATTRIB2,
              float4 extra : ATTRIB3, uint vertex : SV_VertexID) {
    uint edge = vertex / 6;
    uint corner = cornerIndex(vertex);
    float angle = 2 * PI * (edge + (corner == 1 || corner == 2 ? 1 : 0)) / 8;
    float3 tangent = normalize(second.xyz - first.xyz + float3(0, .000001, 0));
    float3 side = normalize(cross(tangent, abs(tangent.y) > .95 ? float3(1, 0, 0) : float3(0, 1, 0)));
    float3 normal = side * cos(angle) + cross(tangent, side) * sin(angle);
    float3 center = corner >= 2 ? second.xyz : first.xyz;
    float radius = corner >= 2 ? extra.x : first.w;
    return outputVertex(center + radius * normal, normal, color, float2(angle, extra.y), 0);
}
Output dropVS(float4 origin : ATTRIB0, float4 velocity : ATTRIB1, float4 color : ATTRIB2,
              float4 extra : ATTRIB3, uint vertex : SV_VertexID) {
    float age = max(0, eyeTime.w - origin.w);
    float3 p = origin.xyz + velocity.xyz * age - float3(0, 2.9 * age * age, 0);
    float2 corners[6] = {float2(-1,-1), float2(1,-1), float2(1,1),
                         float2(-1,-1), float2(1,1), float2(-1,1)};
    float2 uv = corners[vertex];
    float stretch = 1 + min(1.3, abs(velocity.y - 5.8 * age) * .12);
    p += (cameraRight.xyz * uv.x + cameraUp.xyz * uv.y * stretch) * velocity.w;
    color.a *= saturate((extra.x - age) * 12);
    return outputVertex(p, float3(0, 1, 0), color, uv, 0);
}
Output haloVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    float2 corners[6] = {float2(-1,-1), float2(1,-1), float2(1,1),
                         float2(-1,-1), float2(1,1), float2(-1,1)};
    float2 uv = corners[vertex];
    float3 p = nozzles[instance].xyz + float3(uv.x * .105, .002, uv.y * .105);
    return outputVertex(p, float3(0, 1, 0), lampColors[instance], uv, 0);
}
float3 studio(float3 normal, float3 view) {
    float3 reflected = reflect(-view, normal);
    float box = pow(saturate(dot(reflected, normalize(float3(-.4, .8, 1)))), 48);
    float strip = pow(saturate(dot(reflected, normalize(float3(.8, .3, -.3)))), 100);
    float top = saturate(reflected.y * .5 + .5);
    return float3(.06, .095, .15) + top * float3(.08, .12, .19) + box * 2.2 + strip;
}
float3 lampLighting(float3 p, float3 normal) {
    float3 c = 0;
    [unroll] for (uint i = 0; i < 8; ++i) {
        uint k = i * 3 + 3;
        float3 delta = nozzles[k].xyz - p;
        float attenuation = 1 / (1 + dot(delta, delta) * 18);
        c += lampColors[k].rgb * attenuation * (.35 + .65 * abs(dot(normal, normalize(delta + .0001))));
    }
    return c * (1 + rhythm.x * .9);
}
float4 basinPS(Output i) : SV_TARGET {
    float3 n = normalize(i.normal);
    float3 v = normalize(eyeTime.xyz - i.world);
    float3 base = parameters.x > .5 ? float3(.31, .34, .38) : float3(.025, .032, .045);
    if (i.material > .5) base = parameters.x > .5 ? float3(.58, .62, .67) : float3(.24, .28, .34);
    float brushed = .96 + .04 * sin(atan2(i.world.z, i.world.x) * 1300);
    float3 c = base * (.4 + .6 * saturate(dot(n, normalize(float3(-.4, .8, 1))))) * brushed;
    c += studio(n, v) * (i.material > .5 ? .7 : .15);
    c += lampLighting(i.world, n) * .16;
    float rim = pow(1 - abs(dot(n, v)), 5);
    c += rim * .12;
    return float4(encode(c), 1);
}
float4 waterPS(Output i) : SV_TARGET {
    float2 p = i.world.xz;
    float t = eyeTime.w;
    float2 slope = float2(sin(p.x * 37 + t * 2.2), cos(p.y * 31 - t * 2.7)) * .009;
    float rings = 0;
    [unroll] for (uint j = 0; j < 8; ++j) {
        float2 center = nozzles[j * 3 + 3].xz;
        float2 delta = p - center;
        float r = length(delta);
        float phase = r * 46 - t * 8 - j;
        slope += delta / max(r, .01) * cos(phase) * .018 * exp(-r * 3);
        rings += pow(saturate(sin(phase)), 18) * exp(-r * 5) * .035;
    }
    float3 n = normalize(float3(-slope.x, 1, -slope.y));
    float3 v = normalize(eyeTime.xyz - i.world);
    float fresnel = .025 + .975 * pow(1 - saturate(dot(n, v)), 5);
    // The submerged patterned floor is evaluated through the perturbed normal.
    float2 floorUv = p + refract(-v, n, 1 / 1.333).xz * .085;
    float caustic = pow(saturate(sin(floorUv.x * 64 + sin(floorUv.y * 43 + t)) *
                                cos(floorUv.y * 57 - t * .9)), 5);
    float3 floorColor = parameters.x > .5 ? float3(.10, .19, .23) : float3(.008, .028, .045);
    floorColor += waterTint.rgb * (caustic * .09 + rings * .6);
    float2 uv = i.position.xy / viewport.xy + slope * .025;
    float4 reflection = reflectionImage.Sample(reflectionImage_sampler, uv);
    float3 reflectedColor = pow(max(reflection.rgb, 0), 2.2);
    float3 c = lerp(floorColor, studio(n, v), fresnel * .65);
    c += reflectedColor * reflection.a * .7;
    c += lampLighting(i.world, n) * .18 + rings * float3(.24, .38, .48);
    float edge = pow(saturate(length(p) / 1.316), 18);
    c += edge * float3(.12, .18, .22);
    return float4(encode(c), 1);
}
float4 tubePS(Output i) : SV_TARGET {
    float3 n = normalize(i.normal);
    float3 v = normalize(eyeTime.xyz - i.world);
    float facing = abs(dot(n, v));
    float fresnel = pow(1 - facing, 3);
    float spec = pow(saturate(dot(n, normalize(v + normalize(float3(-.4, .8, 1))))), 90);
    float sparkle = .88 + .12 * sin(i.uv.y * 210 + eyeTime.w * 9);
    float3 c = i.color.rgb * (.12 + .35 * fresnel) + studio(n, v) * (.3 + fresnel * .8);
    c += spec * 2.8 + lampLighting(i.world, n) * .55;
    float alpha = saturate(i.color.a * (.5 + fresnel * .3 + spec * .25));
    return float4(encode(c * sparkle) * alpha, alpha);
}
float4 dropPS(Output i) : SV_TARGET {
    float r2 = dot(i.uv, i.uv);
    float coverage = saturate((1 - r2) / max(fwidth(r2), .04));
    clip(coverage - .01);
    float z = sqrt(saturate(1 - r2));
    float3 n = normalize(cameraRight.xyz * i.uv.x + cameraUp.xyz * i.uv.y +
                         normalize(eyeTime.xyz - i.world) * z);
    float3 v = normalize(eyeTime.xyz - i.world);
    float spec = pow(saturate(dot(n, normalize(v + normalize(float3(-.4, .8, 1))))), 45);
    float fresnel = pow(1 - z, 3);
    float3 c = i.color.rgb * (.16 + fresnel * .4) + studio(n, v) * .45 + spec * 4;
    float alpha = coverage * i.color.a * (.6 + .35 * fresnel);
    return float4(encode(c) * alpha, alpha);
}
float4 haloPS(Output i) : SV_TARGET {
    float r = length(i.uv);
    float alpha = min(.95, exp(-r * r * 7) * .35 * saturate(1 - r) * (1 + rhythm.x * 2));
    float core = exp(-r * r * 100);
    float3 c = encode(i.color.rgb * (1 + core * 3));
    return float4(c * alpha, alpha);
}
)hlsl";
}

const char* fountainShaderSource() {
    return kSource;
}
}  // namespace cd::scene3d
