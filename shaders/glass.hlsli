// Liquid Glass Fidelity. Vertex-stage ray construction, Shader Model 5.
// Geometry, transforms and material are the only inputs. The caller samples
// and filters radiance separately. +Y points down the stage; +Z faces the eye.
#ifndef LIQUID_GLASS_RAYS_INCLUDED
#define LIQUID_GLASS_RAYS_INCLUDED

struct GlassSurface {
    // Local distance from the visible centre and size, in short sides.
    float2 q, extent;
    // Poisson potential (u, du/dx, du/dy) sampled in the same local space.
    float3 field;
    float2 centre;       // stage units
    float span;          // visible short side in stage units
    float2 rotation;     // (cos, sin), clockwise in the top-left coordinate system
};

struct GlassLoad {
    float2 contact;      // stage units
    float contactWeight; // pressure when a touch exists, otherwise zero
    float pressure;      // 0..1
    float thickness;     // 0.2..0.8 short sides
    float sag;           // 0..thickness
    float ior;           // 1..2 (air is 1)
    float strength;      // 0..2
};

struct GlassMapping {
    float3 rowX, rowY;   // affine stage -> source, translation in the last column
    float2 size;         // positive source dimensions in those same units
};

struct GlassRays {
    float3 normal;
    float pathLength;
    float2 directUV, returnUV, mirrorUV;
    float2 offset;       // in stage axes, normalized by the visible short side
    float backReflectance;
    float exitSine;      // unclamped, >= 1 means no direct transmission
    float2 touch;        // stage distance to contact in aperture radii
};

float2 GlassRotate(float2 v, float2 cs) {
    return float2(cs.x * v.x - cs.y * v.y, cs.y * v.x + cs.x * v.y);
}

float2 GlassMap(float2 p, GlassMapping mapping) {
    float3 h = float3(p, 1.0);
    return float2(dot(h, mapping.rowX), dot(h, mapping.rowY)) / mapping.size;
}

GlassRays GlassTrace(GlassSurface g, GlassLoad load, GlassMapping mapping) {
    GlassRays result;
    float2 position = g.centre + g.span * GlassRotate(g.q, g.rotation);
    float2 lever = GlassRotate((load.contact - g.centre) / g.span,
                               g.rotation * float2(1, -1));
    float arm = 0.5 * length(g.extent);
    float2 tilt = load.sag * load.contactWeight * lever / (arm * max(arm, length(lever)));
    float z = 2.0 * sqrt(max(g.field.x, 0.0));
    float ratio = load.sag / load.thickness;
    float denom = max(ratio + (1.0 - ratio) * z, 1e-6);
    float rise = load.sag * z / denom;
    float derivative = load.sag * ratio / (denom * denom);
    float inflation = sqrt(1.0 + load.pressure);
    float compression = load.pressure * load.sag;
    float base = max(load.thickness - load.sag, arm * length(tilt));
    float height = base - dot(g.q, tilt) + inflation * rise - 0.5 * compression * z * z;
    float2 slope = z * tilt - 2.0 * (inflation * derivative - compression * z) * g.field.yz;
    float3 normal = normalize(float3(GlassRotate(slope, g.rotation), max(z, 1e-6)));

    const float3 eye = float3(0, 0, -1);
    float3 ray = load.ior == 1.0 ? eye : refract(eye, normal, 1.0 / load.ior);
    float travel = max(height, 0.0) / -ray.z;
    float2 lateral = load.ior * ray.xy;
    float sin2 = dot(lateral, lateral);
    float exitCos = sqrt(max(0.0, 1.0 - sin2));
    float insideCos = -ray.z;
    float rs = (load.ior * insideCos - exitCos) / (load.ior * insideCos + exitCos);
    float rp = (insideCos - load.ior * exitCos) / (insideCos + load.ior * exitCos);
    float back = sin2 >= 1.0 ? 1.0 : saturate(0.5 * (rs * rs + rp * rp));
    float focal = 0.5 / inflation;
    // The bounded direction at total reflection is only a continuation.
    // The compositing step must give that branch zero transmission.
    float2 projected = 2.0 * lateral / (max(1.0, length(lateral)) + exitCos);
    float2 offset = load.strength * (travel * ray.xy + focal * projected);
    float2 returned = position + g.span * load.strength * (3.0 * travel * ray.xy + focal * projected);
    float3 reflected = reflect(eye, normal);
    float2 ground = position + g.span * (height + focal) * 2.0 * reflected.xy / (1.0 + abs(reflected.z));
    result.normal = normal;
    result.pathLength = travel;
    result.directUV = GlassMap(position + g.span * offset, mapping);
    result.returnUV = GlassMap(returned, mapping);
    result.mirrorUV = GlassMap(ground, mapping);
    result.offset = offset;
    result.backReflectance = back;
    result.exitSine = sqrt(sin2);
    result.touch = (position - load.contact) / (0.5 * g.span);
    return result;
}

#endif
