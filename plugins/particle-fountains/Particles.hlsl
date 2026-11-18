cbuffer Parameters : register(b0) {
    float2 outputSize; float2 origin;
    float2 clipMinimum; float2 clipMaximum;
    float unit; float dpi; float interpolation; uint count;
    uint phase; uint nozzles; uint mainStart; uint flags;
    uint4 baseColors;
    uint highlight; uint atlasWidth; uint atlasHeight; float inverseNozzles;
    float2 positionStretch; float2 reserved;
};
Buffer<uint> palette : register(t0);
Texture2D<float4> circles : register(t1);
SamplerState linearSampler : register(s0);

struct Input {
    float2 position : POSITION;
    float radius : RADIUS;
    float opacity : OPACITY;
    float spectrum : SPECTRUM;
    float accent : ACCENT;
    int2 delta : DELTA;
    uint id : SV_InstanceID;
    uint vertex : SV_VertexID;
};
struct Output {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};
float4 unpack(uint color) {
    return float4((color >> 24) & 255, (color >> 16) & 255, (color >> 8) & 255, color & 255);
}
Output VertexMain(Input input) {
    Output result = (Output)0;
    result.position = float4(2, 2, 0, 1);
    if (input.opacity <= 0 || input.id >= count) return result;
    const float intensity = saturate(.2 * input.spectrum + .8 * input.accent);
    // For <=28800 IDs and <=191 nozzles, FP32 error is below .001.
    // Bias only the exact integer boundaries; the next fraction is >=1/191.
    const uint row = uint(float(input.id) * inverseNozzles + .001);
    const uint nozzle = input.id - row * nozzles;
    const uint streamHue = (flags & 4) ? 0 : uint(float(min(nozzle, mainStart) * 256) * inverseNozzles + .001) + (row & 7);
    float4 tint;
    if (flags & 1) {
        tint = unpack(palette[uint(intensity * 31) * 256 + ((phase + streamHue) & 255)]);
    } else {
        tint = floor(lerp(unpack(baseColors[input.id & 3]), unpack(highlight), (flags & 2) ? intensity : 0) + .5);
    }
    tint.a = floor(tint.a * saturate(input.opacity * min(1, .68 + .05 * input.spectrum + .3 * input.accent)) + .5);
    tint /= 255;
    result.color = float4(tint.rgb * tint.a, tint.a);
    const float size = 2 * input.radius * unit * (1 + .08 * input.spectrum + .8 * input.accent);
    uint diameter = 8, index = 0;
    while (float(diameter) < size * dpi && diameter < 512u) { diameter *= 2u; ++index; }
    const float2 corners[4] = {float2(-.5,-.5),float2(.5,-.5),float2(-.5,.5),float2(.5,.5)};
    const float2 corner = corners[input.vertex];
    const float2 center = origin + (input.position - (1 - interpolation) * float2(input.delta) / 256) * unit * positionStretch;
    const float2 pixel = (center + corner * size * (diameter + 2) / diameter) * dpi;
    result.position = float4(pixel.x * 2 / outputSize.x - 1, 1 - pixel.y * 2 / outputSize.y, 0, 1);
    result.uv = (float2(diameter - 8 + 2 * index, 0) + (corner + .5) * (diameter + 2)) / float2(atlasWidth, atlasHeight);
    return result;
}
float4 PixelMain(Output input) : SV_Target {
    clip(input.position.xy - clipMinimum);
    clip(clipMaximum - input.position.xy);
    return circles.Sample(linearSampler, input.uv) * input.color;
}
