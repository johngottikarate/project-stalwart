// interior.hlsli - window glass: flat sheet glass with Fresnel sky reflection, and an
// interior-mapped room behind it (ray vs. box in the window's T/B/-N frame). Flats get
// procedural faded wallpaper, brown linoleum, an off-white ceiling, a door or wardrobe on the
// back wall and sometimes a wall carpet; stairwells get the two-tone painted landing.
#ifndef STALWART_INTERIOR_HLSLI
#define STALWART_INTERIOR_HLSLI

#include "weathering.hlsli"

// ---- tunables -------------------------------------------------------------------------
static const float  ROOM_W            = 3.2;
static const float  ROOM_H            = 2.7;
static const float  ROOM_D            = 4.5;
static const float  SILL_HEIGHT       = 0.85;   // floor is this far below the window's bottom edge
static const float  ROOM_LAMP_I       = 4.2;    // warm ceiling lamp (pi-premultiplied irradiance at 1 m)
static const float3 LAMP_2700K        = float3(1.0, 0.57, 0.26);
static const float  LAMP_CORE         = 14.0;   // radiance of the visible shade/bulb
static const float  UNLIT_LEAK        = 0.035;  // sky light that reaches the room of an unlit flat
static const float  TV_CHANCE         = 0.05;   // fraction of dark flats with a TV on
static const float  TV_I              = 0.9;
static const float  STAIR_TUBE_I      = 3.0;
static const float3 STAIR_TUBE_COL    = float3(0.74, 1.0, 0.84);
static const float3 GLASS_TRANSMIT    = float3(0.80, 0.86, 0.83);
static const float  CURTAIN_Z         = 0.10;   // curtain plane behind the glass (m)

float3 Fade(float3 c, float amount) { return lerp(c, Luma(c).xxx, amount); }

float3 WallpaperColor(float2 c, float seed)
{
    float hs = HashF(seed + 0.11);
    float3 base = hs < 0.2 ? float3(0.56, 0.48, 0.36)   // beige
                : hs < 0.4 ? float3(0.40, 0.45, 0.35)   // dusty green
                : hs < 0.6 ? float3(0.42, 0.46, 0.52)   // pale blue
                : hs < 0.8 ? float3(0.55, 0.42, 0.40)   // old rose
                :            float3(0.55, 0.47, 0.30);  // ochre
    float3 ink = base * float3(0.72, 0.68, 0.66);
    float style = HashF(seed + 0.29);
    float m = 0.0;
    if (style < 0.3)
    {   // stripes: wide band + hairline
        float s = frac(c.x / 0.21);
        m = smoothstep(0.42, 0.45, s) * (1.0 - smoothstep(0.62, 0.65, s)) * 0.7 + (abs(s - 0.85) < 0.015 ? 0.6 : 0.0);
    }
    else if (style < 0.6)
    {   // lozenges on a half-drop grid
        float2 q = c / float2(0.13, 0.17);
        q.x += floor(q.y) * 0.5;
        float2 f = abs(frac(q) - 0.5);
        m = 1.0 - smoothstep(0.17, 0.21, f.x + f.y * 0.8);
    }
    else if (style < 0.85)
    {   // blotchy "floral" sprigs
        float cl = Cells(c * float2(7.0, 6.0) + seed * 13.0);
        m = (1.0 - smoothstep(0.18, 0.26, cl)) * 0.8 + (abs(frac(c.x / 0.3) - 0.5) < 0.01 ? 0.3 : 0.0);
    }
    else
    {   // plain distemper paint
        m = (VNoise(c * 3.0) - 0.5) * 0.3;
    }
    float3 col = lerp(base, ink, saturate(m));
    col = Fade(col, 0.3) * lerp(0.85, 1.05, VNoise(c * 0.9 + seed * 7.0)); // sun-faded, patchy
    if (c.y < 0.09) col = float3(0.16, 0.10, 0.06);                        // skirting board
    return col;
}

float3 WallCarpet(float2 c, float2 lo, float2 hi, out float mask)
{
    mask = all(c > lo) && all(c < hi) ? 1.0 : 0.0;
    float2 q = (c - lo) / (hi - lo);
    float2 e = min(q, 1.0 - q);
    float border = min(e.x, e.y * 0.8) < 0.08 ? 1.0 : 0.0;
    float2 r = abs(q - 0.5) * float2(6.0, 5.0);
    float med = abs(frac(r.x + r.y) - 0.5) < 0.12 ? 1.0 : 0.0;
    float3 red = float3(0.30, 0.055, 0.045);
    float3 col = lerp(red, float3(0.10, 0.06, 0.05), med * 0.8);
    col = lerp(col, float3(0.36, 0.25, 0.10), border * (0.5 + 0.5 * VNoise(c * 40.0)));
    return col;
}

struct RoomHit
{
    float3 p;       // hit in room space (x across, y up from floor, z depth)
    float3 n;       // inward-facing surface normal in room space
    int    face;    // 0 back, 1 side -x, 2 side +x, 3 floor, 4 ceiling
    float  t;
};

RoomHit TraceRoom(float3 o, float3 dir, float W, float H, float D)
{
    float3 dsafe = float3(abs(dir.x) < 1e-4 ? 1e-4 : dir.x, abs(dir.y) < 1e-4 ? 1e-4 : dir.y, max(dir.z, 1e-4));
    float tx = ((dsafe.x > 0.0 ? 0.5 * W : -0.5 * W) - o.x) / dsafe.x;
    float ty = ((dsafe.y > 0.0 ? H : 0.0) - o.y) / dsafe.y;
    float tz = (D - o.z) / dsafe.z;
    RoomHit r;
    r.t = min(tz, min(tx, ty));
    r.t = max(r.t, 0.0);
    r.p = o + dir * r.t;
    if (r.t == tz)      { r.face = 0; r.n = float3(0, 0, -1); }
    else if (r.t == tx) { r.face = dsafe.x > 0.0 ? 2 : 1; r.n = float3(dsafe.x > 0.0 ? -1 : 1, 0, 0); }
    else                { r.face = dsafe.y > 0.0 ? 4 : 3; r.n = float3(0, dsafe.y > 0.0 ? -1 : 1, 0); }
    return r;
}

// Fake contact occlusion toward the room's edges.
float RoomCornerAO(float3 p, float W, float H, float D, int face)
{
    float dx = 0.5 * W - abs(p.x);
    float dy = min(p.y, H - p.y);
    float dz = D - p.z;
    float m = face == 0 ? min(dx, dy) : (face <= 2 ? min(dy, dz) : min(dx, dz));
    return lerp(0.55, 1.0, smoothstep(0.0, 0.7, m));
}

// Lambert irradiance from a small lamp at lp (pi-premultiplied), optional downward shade.
float LampE(float3 p, float3 n, float3 lp, float I, float shade)
{
    float3 toL = lp - p;
    float d2 = max(dot(toL, toL), 0.05);
    float3 l = toL * rsqrt(d2);
    float down = lerp(1.0, saturate(0.35 + 0.9 * -l.y), shade); // light leaving the shade downward
    return I * saturate(dot(n, l)) * down / d2;
}

// Glow of a point emitter seen along the ray, if in front of the hit.
float PointGlow(float3 o, float3 dir, float tMax, float3 lp, float radius)
{
    float s = dot(lp - o, dir);
    if (s <= 0.0 || s > tMax + 0.05) return 0.0;
    float3 c = o + dir * s - lp;
    float d2 = dot(c, c);
    return exp(-d2 / (radius * radius)) + 0.06 * radius * radius / (d2 + radius * radius);
}

struct InteriorOut
{
    float3 radiance;
    float  lightLevel; // rough brightness of the room light, for backlighting the curtain
    float3 lampPos;
    float  lampI;
};

InteriorOut ShadeFlat(float3 o, float3 dir, float seed, float lampScale, float3 skyAmb)
{
    float W = ROOM_W * lerp(0.9, 1.12, HashF(seed + 0.51));
    float D = ROOM_D * lerp(0.85, 1.12, HashF(seed + 0.63));
    float H = ROOM_H;
    RoomHit r = TraceRoom(o, dir, W, H, D);

    float3 alb;
    if (r.face == 0)
    {
        float2 c = float2(r.p.x + 0.5 * W, r.p.y);
        alb = WallpaperColor(c, seed);
        float pick = HashF(seed + 0.77);
        if (pick < 0.5)
        {   // door
            float x0 = lerp(0.3, W - 1.2, HashF(seed + 0.81));
            float inDoor = (c.x > x0 && c.x < x0 + 0.85 && c.y < 2.05) ? 1.0 : 0.0;
            float frameLine = (c.x > x0 - 0.06 && c.x < x0 + 0.91 && c.y < 2.11) ? 1.0 : 0.0;
            float3 doorCol = HashF(seed + 0.83) < 0.5 ? float3(0.52, 0.50, 0.45) : float3(0.25, 0.15, 0.08);
            alb = lerp(alb, doorCol * 0.85, frameLine);
            alb = lerp(alb, doorCol * (abs(c.y - 1.0) < 0.01 ? 0.6 : 1.0), inDoor);
        }
        else
        {   // wardrobe / sideboard wall unit
            float x0 = lerp(0.2, W - 2.2, HashF(seed + 0.85));
            float wdt = lerp(1.2, 2.0, HashF(seed + 0.87));
            float inW = (c.x > x0 && c.x < x0 + wdt && c.y < 2.1) ? 1.0 : 0.0;
            float panel = abs(frac((c.x - x0) / 0.5) - 0.5) > 0.47 ? 0.6 : 1.0;
            float shelf = (c.y > 0.95 && c.y < 1.45 && frac((c.x - x0) / 0.5) > 0.1) ? 1.4 : 1.0;
            alb = lerp(alb, float3(0.19, 0.11, 0.06) * panel * shelf, inW);
        }
    }
    else if (r.face <= 2)
    {
        float2 c = float2(r.face == 1 ? r.p.z : D - r.p.z, r.p.y);
        alb = WallpaperColor(c + float2(r.face * 3.7, 0), seed);
        bool carpetSide = (HashF(seed + 0.91) < 0.5) == (r.face == 1);
        if (HashF(seed + 0.93) < 0.45 && carpetSide)
        {
            float m;
            float3 cc = WallCarpet(float2(r.p.z, r.p.y), float2(1.0, 0.75), float2(3.0, 2.15), m);
            alb = lerp(alb, cc, m);
        }
    }
    else if (r.face == 3)
    {
        float2 c = r.p.xz;
        float plank = abs(frac(c.x / 0.12 + floor(c.y / 0.6) * 0.5) - 0.5) > 0.47 ? 0.8 : 1.0;
        alb = float3(0.27, 0.155, 0.08) * plank * lerp(0.85, 1.1, VNoise(c * 2.0));
        // worn path toward the door
        alb *= lerp(1.0, 1.15, smoothstep(0.6, 0.0, abs(c.x)) * 0.5);
    }
    else
    {
        alb = float3(0.70, 0.68, 0.62) * lerp(0.9, 1.0, VNoise(r.p.xz * 1.5));
    }
    float ao = RoomCornerAO(r.p, W, H, D, r.face);

    InteriorOut io;
    io.lampPos = float3(lerp(-0.3, 0.3, HashF(seed + 0.41)), H - 0.5, D * 0.5);
    io.lampI = ROOM_LAMP_I * lampScale * lerp(0.75, 1.2, HashF(seed + 0.43));
    float3 rad = 0;
    if (lampScale > 0.0)
    {
        float E = LampE(r.p, r.n, io.lampPos, io.lampI, 1.0);
        float bounce = io.lampI * 0.085;
        rad += alb * LAMP_2700K * (E + bounce) * ao;
        float glow = PointGlow(o, dir, r.t, io.lampPos, 0.16);
        rad += LAMP_2700K * float3(1.0, 0.85, 0.7) * LAMP_CORE * lampScale * glow;
    }
    // light leaking in from the dusk sky (falls off with depth)
    rad += alb * skyAmb * UNLIT_LEAK * exp(-r.p.z * 0.45) * ao;

    // TV in some dark flats: cold flicker from the back of the room
    if (lampScale <= 0.0 && HashF(seed + 0.97) < TV_CHANCE)
    {
        float tvX = lerp(-0.6, 0.6, HashF(seed + 0.99));
        float3 tvP = float3(tvX, 0.85, D - 0.45);
        float n = VNoise1(g.time * 7.0 + seed * 91.0) * 0.6 + VNoise1(g.time * 1.7 + seed * 13.0) * 0.4;
        // mostly each TV's own noise; the shared picture-change signal only nudges it, so TVs don't pulse in sync
        float flick = (0.8 + 0.2 * g.flicker.z) * (0.55 + 0.45 * n);
        float3 tvCol = float3(0.45, 0.6, 1.0) * TV_I * flick;
        rad += alb * tvCol * (LampE(r.p, r.n, tvP, 1.0, 0.0) + 0.05) * ao;
        if (r.face == 0 && abs(r.p.x - tvX) < 0.28 && abs(r.p.y - 0.85) < 0.2)
            rad += tvCol * 1.3;
        io.lightLevel = Luma(tvCol) * 0.2;
    }
    else
    {
        io.lightLevel = io.lampI * 0.25;
    }
    io.radiance = rad;
    return io;
}

float3 ShadeStairwell(float3 o, float3 dir, float seed, float3 skyAmb)
{
    float W = 2.6, H = 2.8, D = 2.7;
    RoomHit r = TraceRoom(o, dir, W, H, D);
    float3 alb;
    float x01 = r.p.x / W + 0.5;
    if (r.face <= 2)
    {
        float y = r.p.y;
        float3 oilPaint = HashF(seed + 0.2) < 0.6 ? float3(0.16, 0.30, 0.27) : float3(0.18, 0.24, 0.34);
        float3 whitewash = float3(0.55, 0.56, 0.52) * lerp(0.75, 1.0, Fbm(float2(r.p.x + r.p.z, y) * 2.0, 3));
        alb = y < 1.5 ? oilPaint * lerp(0.85, 1.05, VNoise(float2(r.p.x + r.p.z, y) * 4.0)) : whitewash;
        if (abs(y - 1.5) < 0.015) alb = float3(0.08, 0.1, 0.09);
        if (r.face == 0)
        {   // the next flight running up across the back wall, with its handrail
            float rise = 0.05 + x01 * 1.6;
            if (y < rise) alb = float3(0.24, 0.235, 0.22) * (frac(r.p.x / 0.28) < 0.12 ? 0.7 : 1.0);
            if (abs(y - (rise + 0.9)) < 0.025) alb = float3(0.12, 0.07, 0.04);
        }
    }
    else if (r.face == 3)
    {
        alb = float3(0.26, 0.24, 0.22) * (any(frac(r.p.xz / 0.15) < 0.05) ? 0.75 : 1.0);
    }
    else
    {
        alb = float3(0.58, 0.58, 0.55);
    }
    float ao = RoomCornerAO(r.p, W, H, D, r.face);
    // Only about one landing in eight has a tired tube, unless the shot asks for all of them (flicker.w).
    float flick = (g.flicker.w > 0.5 || HashF(seed + 0.71) < 0.125) ? g.flicker.x : 1.0;
    float3 tube = float3(0.0, H - 0.08, D * 0.55);
    float E = 0.0;
    [unroll] for (int i = -1; i <= 1; ++i) // tube as three points along x
        E += LampE(r.p, r.n, tube + float3(i * 0.4, 0, 0), STAIR_TUBE_I / 3.0, 0.0);
    float3 rad = alb * STAIR_TUBE_COL * (E + STAIR_TUBE_I * 0.06) * flick * ao;
    rad += alb * skyAmb * UNLIT_LEAK * ao;
    // visible tube
    float tt = (tube.z - o.z) / max(dir.z, 1e-4);
    if (tt < r.t)
    {
        float3 q = o + dir * tt;
        float dy = abs(q.y - tube.y);
        float glow = exp(-Sq(dy / 0.025)) * (abs(q.x) < 0.6 ? 1.0 : 0.0) + 0.04 * exp(-dy / 0.25) * (abs(q.x) < 0.9 ? 1.0 : 0.0);
        rad += STAIR_TUBE_COL * 9.0 * glow * flick;
    }
    return rad;
}

float3 CurtainColor(float seed, out float sheer)
{
    float h = HashF(seed + 0.31);
    sheer = 0.0;
    if (h < 0.22) return float3(0.60, 0.50, 0.37);           // beige
    if (h < 0.40) return float3(0.33, 0.10, 0.10);           // faded maroon
    if (h < 0.55) return float3(0.52, 0.40, 0.13);           // mustard
    if (h < 0.70) return float3(0.30, 0.37, 0.26);           // faded green
    sheer = 1.0;
    return float3(0.72, 0.71, 0.67);                         // net lace
}

// Full glass shading: reflection (through ShadeLit with a glass surface) + interior.
float3 ShadeGlass(PixelIn pin, float3 V, float sunShadow)
{
    float4 w = pin.windowRect;
    bool hasWin = (w.z - w.x) > 0.05 && (w.w - w.y) > 0.05;
    float2 p, roomOrigin;
    float halfWinW;
    if (hasWin)
    {
        p = pin.panelPos;
        roomOrigin = float2(0.5 * (w.x + w.z), w.y - SILL_HEIGHT);
        halfWinW = 0.5 * (w.z - w.x);
    }
    else
    {
        p = pin.uv;
        roomOrigin = float2(floor(p.x / ROOM_W) * ROOM_W + 0.5 * ROOM_W, floor(p.y / 2.8) * 2.8 + 0.1);
        halfWinW = 0.6;
    }

    // Flat glass (the owner disliked the drawn-glass ripple: it made reflections and rooms wobble).
    float sd = pin.seed * 57.0;
    float3 Nw = pin.Ng;
    // Size of one screen pixel on the glass, in metres: detail finer than this is faded to its
    // average, so curtain folds and lace don't turn into shimmering moire at a distance.
    float pixelM = length(pin.wpos - g.cameraPos) * (1.0 / max(g.screenSize.y, 1.0));

    // Reflection: dielectric, near-mirror. Also catches lamp highlights and the sun.
    Surface gs = DefaultSurface();
    gs.albedo = 0.0; gs.rough = 0.05; gs.f0 = 0.04; gs.N = Nw; gs.occl = pin.ao;
    float3 refl = ShadeLit(gs, pin.wpos, pin.Ng, V, sunShadow);

    // Interior ray in room space (x along T, y along B, z into the room).
    float3 dirW = -V;
    float3 dir = float3(dot(dirW, pin.T), dot(dirW, pin.B), dot(dirW, -pin.Ng));
    dir.z = max(dir.z, 0.03);
    dir = normalize(dir);
    float3 o = float3(p.x - roomOrigin.x, p.y - roomOrigin.y, 0.0);

    float3 skyAmb = SkyRadiance(pin.Ng, max(SkyMipCount() - 5.0, 0.0));
    float3 interior;
    float lightLevel = 0.0;
    float3 lampPos = 0;
    float lampI = 0;
    if ((pin.flags & VF_STAIRWELL) != 0u)
    {
        interior = ShadeStairwell(o, dir, pin.seed, skyAmb);
        lightLevel = STAIR_TUBE_I * 0.25 * ((g.flicker.w > 0.5 || HashF(pin.seed + 0.71) < 0.125) ? g.flicker.x : 1.0);
    }
    else
    {
        float lampScale = (pin.flags & VF_GLASS_LIT) != 0u ? 1.0 : 0.0;
        if ((pin.flags & VF_HERO) != 0u) lampScale = max(lampScale, saturate(g.heroWindowOn));
        InteriorOut io = ShadeFlat(o, dir, pin.seed, lampScale, skyAmb);
        interior = io.radiance;
        lightLevel = io.lightLevel;
        lampPos = io.lampPos;
        lampI = io.lampI;
    }

    // Curtain layer just behind the glass.
    if ((pin.flags & VF_CURTAIN) != 0u)
    {
        float sheer;
        float3 cc = CurtainColor(pin.seed, sheer);
        float tc = CURTAIN_Z / dir.z;
        float3 q = o + dir * tc;
        float cover;
        float opac;
        float footprint = pixelM / max(dir.z, 0.2);            // grows at grazing angles
        float foldFade = 1.0 - smoothstep(0.11 * 0.12, 0.11 * 0.45, footprint);
        float fold = sin(q.x * (TWO_PI / 0.11) + VNoise(float2(q.x * 3.0, pin.seed * 9.0)) * 3.0) * foldFade;
        if (sheer > 0.5)
        {
            cover = 1.0;
            float laceFade = 1.0 - smoothstep(0.045 * 0.12, 0.045 * 0.45, footprint);
            float holes = lerp(0.45, smoothstep(0.25, 0.4, Cells(q.xy * 22.0 + pin.seed * 31.0)), laceFade);
            opac = lerp(0.25, 0.55, holes) * (0.85 + 0.15 * fold);
        }
        else
        {
            float drawL = lerp(0.15, 0.75, HashF(pin.seed + 0.53)) * halfWinW;
            float drawR = lerp(0.15, 0.75, HashF(pin.seed + 0.57)) * halfWinW;
            float edgeL = -halfWinW - 0.2 + drawL + 0.2;
            float edgeR = halfWinW + 0.2 - drawR - 0.2;
            // the hanging edge sways a little with height
            float sway = (VNoise(float2(q.y * 1.5, pin.seed * 5.0)) - 0.5) * 0.06;
            cover = (1.0 - smoothstep(edgeL - 0.01, edgeL + 0.01, q.x + sway)) + smoothstep(edgeR - 0.01, edgeR + 0.01, q.x + sway);
            cover = saturate(cover);
            opac = 0.86 + 0.1 * fold;
        }
        // lit from behind by the room, faintly from the front by the dusk sky
        float3 back = 0;
        if (lampI > 0.0)
            back = LAMP_2700K * lampI / max(dot(lampPos - q, lampPos - q), 0.3) * 0.55;
        else
            back = lightLevel.xxx * 0.4;
        float shading = 0.8 + 0.2 * fold;
        float3 curtainRad = cc * (back * (sheer > 0.5 ? 0.45 : 0.6) + skyAmb * 0.35) * shading;
        interior = lerp(interior, curtainRad, cover * opac);
    }

    float NoV = saturate(dot(Nw, V));
    float F = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
    float3 dust = skyAmb * 0.025 * (0.6 + 0.4 * VNoise(p * 4.0 + sd));
    return refl + (1.0 - F) * GLASS_TRANSMIT * interior + dust;
}

#endif
