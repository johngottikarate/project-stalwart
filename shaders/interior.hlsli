// interior.hlsli - window glass: flat sheet glass with Fresnel sky reflection, and an
// interior-mapped room behind it (ray vs. box in the window's T/B/-N frame).
//
// Flats are living rooms, bedrooms or kitchens, picked per window from the seed and the window
// width. Living rooms: wallpaper, a wall carpet, a lacquered "stenka" wall unit with a glass
// crockery case, a floor rug, a small chandelier or fabric shade. Bedrooms: a bed under a wall
// carpet, a wardrobe, a dimmer shade or bare bulb. Kitchens: a tiled splash-back over cream
// cabinets, a gas stove, a wall cupboard, a fridge by the window, jars on the sill, and often a
// cold fluorescent tube. Very rarely someone stands still in a lit room. Stairwells get the
// two-tone oil-painted landing, mailboxes, a radiator, soot marks and a scrawl.
//
// Everything below a pixel fades to its average: ShadeGlass derives the pixel footprint on the
// glass (pixelM) and every surface widens it by depth and slant (see FootprintAt).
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
static const float3 FLUO_4000K        = float3(0.70, 0.86, 0.80); // kitchen tube: cold and a little green
static const float  LAMP_CORE         = 14.0;   // radiance of the visible shade/bulb
static const float  UNLIT_LEAK        = 0.035;  // sky light that reaches the room of an unlit flat
static const float  TV_CHANCE         = 0.05;   // fraction of dark flats with a TV on
static const float  TV_I              = 0.9;
static const float  FIGURE_CHANCE     = 0.025;  // about one lit window in forty has someone standing in it
static const float  STAIR_TUBE_I      = 3.0;
static const float3 STAIR_TUBE_COL    = float3(0.74, 1.0, 0.84);
static const float3 GLASS_TRANSMIT    = float3(0.80, 0.86, 0.83);
static const float  CURTAIN_Z         = 0.10;   // curtain plane behind the glass (m)
static const float  INNER_PANE_Z      = 0.045;  // paired sashes: inner pane behind the outer (GOST 11214-86; block_gen WindowJoinery)
static const float3 INNER_SASH_PAINT  = float3(0.56, 0.55, 0.50); // aged white alkyd enamel on the inner sash
static const float3 INNER_SASH_STAIRS = float3(0.20, 0.12, 0.075); // the stairwells' brown (weathering.hlsli, ShadeFrame)
static const float  GLASS_GRIME_TILE  = 0.9;    // [textures] set21 (SurfaceImperfections008) tile on the glass (m)

float3 Fade(float3 c, float amount) { return lerp(c, Luma(c).xxx, amount); }

struct RoomHit
{
    float3 p;       // hit in room space (x across, y up from floor, z depth)
    float3 n;       // inward-facing surface normal in room space
    int    face;    // 0 back, 1 side -x, 2 side +x, 3 floor, 4 ceiling, 5 furniture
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
    float m = face == 0 ? min(dx, dy) : (face <= 2 ? min(dy, dz) : (face <= 4 ? min(dx, dz) : 0.5 + p.y));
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

#include "interior_detail.hlsli"

// Pixel footprint (m) on an interior surface: the glass footprint grown with the extra depth t,
// and widened on surfaces seen edge-on.
float FootprintAt(float pixelM, float camDist, float t, float3 dir, float3 n)
{
    float grow = pixelM * (camDist + t) / max(camDist, 0.1);
    return grow / max(abs(dot(dir, n)), 0.2);
}

// ---- room styles ----------------------------------------------------------------------
static const int ROOM_LIVING  = 0;
static const int ROOM_BED     = 1;
static const int ROOM_KITCHEN = 2;
static const int LAMP_BULB    = 0;   // bare bulb on a flex
static const int LAMP_SHADE   = 1;   // fabric shade (abazhur)
static const int LAMP_CHAND   = 2;   // small three-arm chandelier with glass tulips
static const int LAMP_TUBE    = 3;   // ceiling fluorescent tube (kitchens)

struct RoomStyle
{
    int    type;
    int    lamp;
    float3 lampCol;   // colour of the light leaving the fitting
    float  lampMul;
    float3 shadeCol;  // fabric of the shade
};

RoomStyle PickRoom(float seed, float halfWinW, bool loggia, bool hero)
{
    RoomStyle st;
    float hk = HashF(seed + 0.15);
    // narrow windows are mostly kitchens; balcony doors open from living rooms and bedrooms
    float kitchenP = loggia ? 0.0 : (halfWinW < 0.62 ? 0.6 : 0.3);
    st.type = hk < kitchenP ? ROOM_KITCHEN : (HashF(seed + 0.17) < 0.62 ? ROOM_LIVING : ROOM_BED);
    if (hero) st.type = ROOM_LIVING;
    float hl = HashF(seed + 0.19);
    if (st.type == ROOM_LIVING)   st.lamp = hl < 0.45 ? LAMP_CHAND : (hl < 0.8 ? LAMP_SHADE : LAMP_BULB);
    else if (st.type == ROOM_BED) st.lamp = hl < 0.55 ? LAMP_SHADE : LAMP_BULB;
    else                          st.lamp = hl < 0.5 ? LAMP_TUBE : (hl < 0.85 ? LAMP_BULB : LAMP_SHADE);
    if (hero) st.lamp = LAMP_SHADE;
    float hs = HashF(seed + 0.21);
    st.shadeCol = hs < 0.4 ? float3(1.0, 0.62, 0.30) : (hs < 0.7 ? float3(0.95, 0.88, 0.70) : float3(0.85, 0.75, 0.35));
    st.lampCol = LAMP_2700K;
    st.lampMul = st.type == ROOM_BED ? 0.7 : 1.0;
    if (st.lamp == LAMP_SHADE) st.lampCol *= lerp(float3(1, 1, 1), st.shadeCol, 0.35);
    if (st.lamp == LAMP_BULB)  st.lampMul *= 1.1;
    if (st.lamp == LAMP_TUBE)  { st.lampCol = FLUO_4000K; st.lampMul = 0.95; }
    return st;
}

struct InteriorOut
{
    float3 radiance;
    float  lightLevel; // rough brightness of the room light, for backlighting the curtain
    float3 lampPos;
    float  lampI;
    float3 lampCol;
    int    type;
};

// Kitchen back wall: cream cabinets with a worktop, a gas stove, a tiled splash-back, a wall cupboard.
float3 KitchenBackWall(float2 c, float W, float seed, float fp, float3 paint)
{
    float3 alb = paint;
    float tileTop = lerp(1.45, 1.6, HashF(seed + 0.61));
    float3 tile = HashF(seed + 0.62) < 0.65 ? float3(0.66, 0.67, 0.64) : float3(0.45, 0.56, 0.60);
    float grout = max(AAPeriodic(c.x, 0.15, 0.004, fp), AAPeriodic(c.y, 0.15, 0.004, fp));
    float inTiles = Cover(c.y - tileTop, fp);
    alb = lerp(alb, lerp(tile, tile * 0.55, grout), inTiles);
    // wall cupboard
    float cx0 = lerp(0.2, W - 1.4, HashF(seed + 0.64));
    float sdCup = SdBox2(c, float2(cx0 + 0.6, 1.98), float2(0.6, 0.3));
    float3 cream = float3(0.60, 0.57, 0.48);
    float3 cup = cream * (1.0 - 0.45 * AAPeriodic(c.x - cx0, 0.4, 0.006, fp));
    alb = lerp(alb, cup, Cover(sdCup, fp));
    // base cabinets and worktop
    float base = Cover(c.y - 0.86, fp);
    float3 cab = cream * (1.0 - 0.5 * AAPeriodic(c.x - 0.1, 0.5, 0.006, fp));
    cab = lerp(cab, float3(0.25, 0.22, 0.18), AABand(c.y - 0.83, 0.025, fp)); // worktop edge
    alb = lerp(alb, cab, base);
    // gas stove: white enamel, dark oven window, the hob edge, a row of knobs
    float sx = lerp(0.4, W - 0.9, HashF(seed + 0.66));
    float inStove = Cover(SdBox2(c, float2(sx + 0.25, 0.43), float2(0.25, 0.43)), fp);
    float3 stove = float3(0.70, 0.69, 0.64);
    stove = lerp(stove, float3(0.06, 0.05, 0.05), Cover(SdBox2(c, float2(sx + 0.25, 0.38), float2(0.17, 0.14)), fp));
    stove = lerp(stove, float3(0.12, 0.12, 0.12), AABand(c.y - 0.85, 0.012, fp));
    stove = lerp(stove, float3(0.2, 0.2, 0.2), AABand(c.y - 0.72, 0.012, fp) * 0.6);
    alb = lerp(alb, stove, inStove);
    return alb;
}

// Living room wall unit front: lacquered modules, one or two glass crockery cases, a book shelf.
float3 StenkaFront(float2 c, float x0, float seed, float fp)
{
    float3 wood = HashF(seed + 0.71) < 0.6 ? float3(0.20, 0.105, 0.05) : float3(0.30, 0.17, 0.08);
    float u = c.x - x0;
    float module = floor(u / 0.5);
    float seams = AAPeriodic(u, 0.5, 0.006, fp);
    float3 col = wood * (1.0 - 0.5 * seams);
    float glassMod = floor(lerp(1.0, 3.0, HashF(seed + 0.73)));
    bool isGlass = abs(module - glassMod) < 0.5 || (HashF(seed + 0.75) < 0.5 && abs(module - glassMod - 1.0) < 0.5);
    float inCase = Cover(abs(c.y - 1.35) - 0.38, fp) * (isGlass ? 1.0 : 0.0);
    // behind the glass: shelves of good crockery and crystal that were never used
    float shelf = AAPeriodic(c.y - 0.97, 0.26, 0.01, fp);
    float items = lerp(AAPeriodic(u + HashF(module + seed) * 0.1, 0.07, 0.016, fp), 0.45, smoothstep(0.02, 0.05, fp));
    float rowY = frac((c.y - 0.97) / 0.26);
    float rowMask = lerp(smoothstep(0.1, 0.25, rowY) * (1.0 - smoothstep(0.55, 0.7, rowY)), 0.45, smoothstep(0.04, 0.12, fp));
    float3 caseCol = float3(0.12, 0.09, 0.07) + float3(0.42, 0.40, 0.37) * items * rowMask;
    caseCol = lerp(caseCol, wood * 0.7, shelf);
    col = lerp(col, caseCol, inCase);
    // open shelf band with books
    float books = lerp(AAPeriodic(u * 1.7 + HashF(module + seed + 0.3), 0.06, 0.02, fp), 0.6, smoothstep(0.02, 0.05, fp));
    float bookBand = Cover(abs(c.y - 1.92) - 0.13, fp) * (isGlass ? 0.0 : 1.0);
    col = lerp(col, lerp(float3(0.10, 0.06, 0.04), float3(0.32, 0.12, 0.08), books), bookBand);
    return col;
}

InteriorOut ShadeFlat(float3 o, float3 dir, float seed, float lampScale, float3 skyAmb,
                      RoomStyle st, float pixelM, float camDist)
{
    float W = ROOM_W * lerp(0.9, 1.12, HashF(seed + 0.51));
    float D = ROOM_D * lerp(0.85, 1.12, HashF(seed + 0.63));
    float H = ROOM_H;
    RoomHit r = TraceRoom(o, dir, W, H, D);

    // furniture with real depth
    float carpetSideSign = HashF(seed + 0.91) < 0.5 ? -1.0 : 1.0;   // side wall with the carpet / bed
    float stenX0 = lerp(0.2, W - 2.2, HashF(seed + 0.85)) - 0.5 * W;
    float stenW = lerp(1.5, 2.0, HashF(seed + 0.87));
    bool hasStenka = st.type == ROOM_LIVING && HashF(seed + 0.77) >= 0.35;
    if (hasStenka)
        HitBox(o, dir, float3(stenX0, 0.0, D - 0.45), float3(stenX0 + stenW, 2.2, D), r);
    else if (st.type == ROOM_BED)
    {
        float x1 = carpetSideSign * 0.5 * W;
        float x2 = x1 - carpetSideSign * 0.9;
        HitBox(o, dir, float3(min(x1, x2), 0.0, 1.3), float3(max(x1, x2), 0.45, 3.3), r);
    }
    else if (st.type == ROOM_KITCHEN)
    {
        float x1 = -carpetSideSign * 0.5 * W;
        float x2 = x1 + carpetSideSign * 0.6;
        HitBox(o, dir, float3(min(x1, x2), 0.0, 0.35), float3(max(x1, x2), 1.45, 0.95), r);
    }
    float fp = FootprintAt(pixelM, camDist, r.t, dir, r.n);

    float3 alb;
    float3 kitchenPaint = HashF(seed + 0.68) < 0.5 ? float3(0.42, 0.50, 0.42) : float3(0.55, 0.52, 0.42);
    if (r.face == 5)
    {
        if (st.type == ROOM_LIVING)
            alb = r.n.z < -0.5 ? StenkaFront(float2(r.p.x, r.p.y), stenX0, seed, fp) : float3(0.18, 0.10, 0.05);
        else if (st.type == ROOM_BED)
        {   // bedspread with a faded check
            float3 spread = HashF(seed + 0.88) < 0.5 ? float3(0.42, 0.20, 0.14) : float3(0.30, 0.32, 0.38);
            float check = lerp(AAPeriodic(r.p.z, 0.3, 0.04, fp) + AAPeriodic(r.p.x, 0.3, 0.04, fp), 0.53, smoothstep(0.08, 0.2, fp));
            alb = spread * (1.0 - 0.25 * saturate(check)) * (r.n.y > 0.5 ? 1.0 : 0.8);
        }
        else
        {   // enamelled fridge with a chrome lever handle
            alb = float3(0.66, 0.66, 0.62);
            if (r.n.y < 0.5)
            {
                float u = abs(r.n.z) > 0.5 ? r.p.x : r.p.z;
                alb *= 1.0 - 0.6 * AABand(r.p.y - 1.05, 0.006, fp);
                alb = lerp(alb, float3(0.35, 0.35, 0.36), AABand(r.p.y - 1.0, 0.02, fp) * AABand(u - 0.65, 0.08, fp));
            }
        }
    }
    else if (r.face == 0)
    {
        float2 c = float2(r.p.x + 0.5 * W, r.p.y);
        if (st.type == ROOM_KITCHEN)
            alb = KitchenBackWall(c, W, seed, fp, kitchenPaint);
        else
        {
            alb = WallpaperColor(c, seed, fp);
            if (!hasStenka)
            {   // door to the corridor, or a wardrobe in bedrooms
                float x0 = lerp(0.3, W - 1.3, HashF(seed + 0.81));
                float3 doorCol = HashF(seed + 0.83) < 0.5 ? float3(0.52, 0.50, 0.45) : float3(0.25, 0.15, 0.08);
                float wdt = st.type == ROOM_BED ? 1.2 : 0.85;
                alb = lerp(alb, doorCol * 0.85, Cover(SdBox2(c, float2(x0 + 0.5 * wdt, 1.05), float2(0.5 * wdt + 0.06, 1.06)), fp));
                float3 leaf = doorCol * (1.0 - 0.4 * AABand(c.y - 1.0, 0.01, fp));
                if (st.type == ROOM_BED) leaf *= 1.0 - 0.5 * AABand(c.x - x0 - 0.6, 0.006, fp);
                alb = lerp(alb, leaf, Cover(SdBox2(c, float2(x0 + 0.5 * wdt, 1.025), float2(0.5 * wdt, 1.025)), fp));
            }
        }
    }
    else if (r.face <= 2)
    {
        float2 c = float2(r.face == 1 ? r.p.z : D - r.p.z, r.p.y);
        if (st.type == ROOM_KITCHEN)
        {   // oil paint below, distemper above; tiles carry round from the back wall
            alb = r.p.y < 1.5 ? kitchenPaint * lerp(0.9, 1.05, VNoise(c * 2.0)) : float3(0.62, 0.61, 0.56);
            alb = lerp(alb, kitchenPaint * 0.6, AABand(r.p.y - 1.5, 0.008, fp));
            float tiles = Cover(r.p.y - 1.5, fp) * Cover(0.86 - r.p.y, fp) * Cover(D - 0.7 - r.p.z, fp);
            float grout = max(AAPeriodic(r.p.z, 0.15, 0.004, fp), AAPeriodic(r.p.y, 0.15, 0.004, fp));
            alb = lerp(alb, float3(0.66, 0.67, 0.64) * (1.0 - 0.45 * grout), tiles);
        }
        else
        {
            alb = WallpaperColor(c + float2(r.face * 3.7, 0), seed, fp);
            bool carpetSide = (carpetSideSign < 0.0) == (r.face == 1);
            float carpetP = st.type == ROOM_BED ? 0.75 : 0.55;
            if (carpetSide && HashF(seed + 0.93) < carpetP)
            {
                float m;
                float2 lo = st.type == ROOM_BED ? float2(1.3, 0.55) : float2(1.0, 0.75);
                float2 hi = st.type == ROOM_BED ? float2(3.3, 2.05) : float2(3.0, 2.15);
                float3 cc = WallCarpet(float2(r.p.z, r.p.y), lo, hi, seed, fp, m);
                alb = lerp(alb, cc, m);
            }
        }
    }
    else if (r.face == 3)
    {
        float2 c = r.p.xz;
        if (st.type == ROOM_KITCHEN)
        {   // brown linoleum printed with a tile check
            float chk = (frac(c.x / 0.6) < 0.5) == (frac(c.y / 0.6) < 0.5) ? 1.0 : 0.0;
            chk = lerp(chk, 0.5, smoothstep(0.1, 0.3, fp));
            alb = lerp(float3(0.22, 0.13, 0.07), float3(0.30, 0.20, 0.11), chk);
        }
        else
        {   // painted boards, and a rug in living rooms
            float plank = AAPeriodic(c.x + floor(c.y / 0.6) * 0.06, 0.12, 0.002, fp);
            alb = float3(0.27, 0.155, 0.08) * (1.0 - 0.6 * plank) * lerp(0.85, 1.1, VNoise(c * 2.0));
            alb *= lerp(1.0, 1.15, smoothstep(0.6, 0.0, abs(c.x)) * 0.5);   // worn path toward the door
            if (st.type == ROOM_LIVING)
            {
                float m;
                float3 rug = WallCarpet(c, float2(-0.9, 0.9), float2(0.9, 3.3), seed + 0.5, fp, m);
                alb = lerp(alb, rug * 0.9, m);
            }
        }
    }
    else
    {
        alb = float3(0.70, 0.68, 0.62) * lerp(0.9, 1.0, VNoise(r.p.xz * 1.5));
    }
    float ao = RoomCornerAO(r.p, W, H, D, r.face);

    InteriorOut io;
    io.type = st.type;
    io.lampCol = st.lampCol;
    io.lampPos = float3(lerp(-0.3, 0.3, HashF(seed + 0.41)), H - (st.lamp == LAMP_BULB ? 0.4 : 0.55), D * 0.5);
    if (st.lamp == LAMP_TUBE) io.lampPos = float3(0.0, H - 0.06, D * 0.5);
    io.lampI = ROOM_LAMP_I * lampScale * st.lampMul * lerp(0.75, 1.2, HashF(seed + 0.43));
    float3 rad = 0;
    if (lampScale > 0.0)
    {
        float E = 0.0;
        if (st.lamp == LAMP_TUBE)
        {
            [unroll] for (int i = -1; i <= 1; ++i)
                E += LampE(r.p, r.n, io.lampPos + float3(i * 0.4, 0, 0), io.lampI / 3.0, 0.0);
        }
        else
            E = LampE(r.p, r.n, io.lampPos, io.lampI, st.lamp == LAMP_SHADE ? 1.0 : (st.lamp == LAMP_CHAND ? 0.3 : 0.0));
        float bounce = io.lampI * 0.085;
        rad += alb * st.lampCol * (E + bounce) * ao;

        // the fitting itself
        float fpL = FootprintAt(pixelM, camDist, io.lampPos.z / dir.z, dir, float3(0, 0, -1));
        float core = LAMP_CORE * lampScale;
        float3 glowCol = st.lampCol * float3(1.0, 0.85, 0.7);
        if (st.lamp == LAMP_BULB)
            rad += glowCol * core * 1.2 * PointGlowAA(o, dir, r.t, io.lampPos, 0.09, fpL);
        else if (st.lamp == LAMP_CHAND)
        {
            [unroll] for (int k = 0; k < 3; ++k)
            {
                float ang = float(k) * (TWO_PI / 3.0) + seed * 5.0;
                float3 tp = io.lampPos + float3(cos(ang) * 0.22, -0.04, sin(ang) * 0.22);
                rad += glowCol * core * 0.45 * PointGlowAA(o, dir, r.t, tp, 0.07, fpL);
            }
        }
        else if (st.lamp == LAMP_SHADE)
        {   // a fabric drum-cone seen side on, glowing through; the bulb peeps out underneath
            float ts = (io.lampPos.z - o.z) / dir.z;
            if (ts < r.t)
            {
                float2 q = (o + dir * ts).xy - io.lampPos.xy;
                float hw = lerp(0.27, 0.15, saturate((q.y + 0.1) / 0.24));
                float sdS = max(abs(q.x) - hw, abs(q.y - 0.02) - 0.12);
                float cov = Cover(sdS, fpL);
                float3 shadeRad = st.lampCol * st.shadeCol * core * 0.22 * lerp(1.3, 0.7, saturate((q.y + 0.1) / 0.24));
                rad = lerp(rad, shadeRad, cov);
                // flex up to the ceiling rose
                float cord = AABand(q.x, 0.004, fpL) * step(0.14, q.y) * (1.0 - cov);
                rad = lerp(rad, alb * 0.1 * st.lampCol, cord * 0.8);
            }
            rad += glowCol * core * 0.5 * PointGlowAA(o, dir, r.t, io.lampPos - float3(0, 0.1, 0), 0.06, fpL);
        }
        else
        {   // ceiling tube
            float tt = (io.lampPos.z - o.z) / dir.z;
            if (tt < r.t)
            {
                float3 q = o + dir * tt;
                float sig = max(0.02, 0.7 * fpL);
                float glow = exp(-Sq((q.y - io.lampPos.y) / sig)) * (0.02 / sig) * Cover(abs(q.x) - 0.6, fpL);
                rad += st.lampCol * core * 0.75 * glow;
            }
        }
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
        if (r.n.z < -0.5 && r.p.z > D - 0.5)
            rad += tvCol * 1.3 * Cover(SdBox2(r.p.xy, float2(tvX, 0.85), float2(0.28, 0.2)), fp);
        io.lightLevel = Luma(tvCol) * 0.2;
    }
    else
    {
        io.lightLevel = io.lampI * 0.25;
    }

    // Very rarely, someone stands in the lit room facing the window, backlit by the lamp, and
    // drifts a few centimetres over minutes. Never on the hero window (its room is chosen apart).
    if (lampScale > 0.0 && HashF(seed + 0.37) < FIGURE_CHANCE)
    {
        float zf = lerp(1.0, 1.6, HashF(seed + 0.38));
        float tf = (zf - o.z) / dir.z;
        if (tf < r.t)
        {
            float3 q = o + dir * tf;
            float fx = lerp(-0.5, 0.5, HashF(seed + 0.39)) + 0.12 * sin(g.time * 0.035 + seed * 40.0);
            float h = lerp(1.6, 1.78, HashF(seed + 0.40));
            float fpF = FootprintAt(pixelM, camDist, tf, dir, float3(0, 0, -1));
            float cov = Cover(FigureSD(float2(q.x - fx, q.y), h, lerp(0.85, 1.1, HashF(seed + 0.42))), fpF);
            float3 figRad = float3(0.05, 0.045, 0.04) * st.lampCol * (io.lampI * 0.085 + 0.02) + skyAmb * 0.004;
            rad = lerp(rad, figRad, cov);
        }
    }
    io.radiance = rad;
    return io;
}

float3 ShadeStairwell(float3 o, float3 dir, float seed, float3 skyAmb, float pixelM, float camDist)
{
    float W = 2.6, H = 2.8, D = 2.7;
    RoomHit r = TraceRoom(o, dir, W, H, D);
    float fp = FootprintAt(pixelM, camDist, r.t, dir, r.n);
    float3 alb;
    float x01 = r.p.x / W + 0.5;
    // mailboxes on one side wall, the radiator on the other; which side is per landing
    int mailFace = HashF(seed + 0.31) < 0.5 ? 1 : 2;
    if (r.face <= 2)
    {
        float y = r.p.y;
        float u = r.face == 0 ? r.p.x : r.p.z;      // along the wall
        float3 oilPaint = HashF(seed + 0.2) < 0.7 ? float3(0.13, 0.25, 0.20) : float3(0.15, 0.20, 0.30);
        float3 whitewash = float3(0.50, 0.50, 0.46) * lerp(0.72, 1.0, Fbm(float2(r.p.x + r.p.z, y) * 2.0, 3));
        float3 paint = oilPaint * lerp(0.85, 1.05, VNoise(float2(r.p.x + r.p.z, y) * 4.0));
        // scuffs and hand marks along the painted dado
        paint *= lerp(1.0, 0.82, smoothstep(0.55, 0.8, VNoise(float2(u * 3.0, y * 1.5) + seed * 7.0)) * step(y, 1.2));
        alb = lerp(paint, whitewash, Cover(1.5 - y, fp));
        alb = lerp(alb, float3(0.08, 0.1, 0.09), AABand(y - 1.5, 0.015, fp));
        if (r.face == 0)
        {   // the next flight running up across the back wall, with its handrail
            float rise = 0.05 + x01 * 1.6;
            float tread = AAPeriodic(r.p.x, 0.28, 0.017, fp);
            alb = lerp(alb, float3(0.24, 0.235, 0.22) * (1.0 - 0.3 * tread), Cover(y - rise, fp));
            alb = lerp(alb, float3(0.12, 0.07, 0.04), AABand(y - rise - 0.9, 0.025, fp));
        }
        else if (r.face == mailFace)
        {   // a block of steel mailboxes, 4 x 2 doors with slots, painted brown
            float sdM = SdBox2(float2(u, y), float2(1.05, 1.3), float2(0.42, 0.22));
            float3 box = float3(0.20, 0.13, 0.07) * lerp(0.85, 1.1, VNoise(float2(u, y) * 6.0));
            box *= 1.0 - 0.6 * max(AAPeriodic(u - 0.63, 0.21, 0.006, fp), AAPeriodic(y - 1.08, 0.22, 0.006, fp));
            box *= 1.0 - 0.6 * AAPeriodic(y - 1.25, 0.22, 0.008, fp);
            alb = lerp(alb, box, Cover(sdM, fp));
        }
        else
        {   // cast-iron radiator under silver paint, and its riser pipe
            float sdR = SdBox2(float2(u, y), float2(1.0, 0.45), float2(0.5, 0.28));
            float3 rad3 = float3(0.36, 0.36, 0.34) * (1.0 - 0.55 * AAPeriodic(u - 0.5, 0.085, 0.014, fp));
            alb = lerp(alb, rad3, Cover(sdR, fp));
            alb = lerp(alb, float3(0.30, 0.30, 0.28), AABand(u - 1.55, 0.02, fp) * Cover(y - 0.75, fp));
        }
        // a scrawl in marker or chalk across the dado on some landings
        if (r.face != 0 && HashF(seed + 0.33) < 0.6)
        {
            float gs = seed * 31.0 + float(r.face);
            float x0 = lerp(0.3, 1.6, HashF(seed + 0.35));
            float sx = u - x0;
            float wave = 0.05 * sin(sx * 23.0 + gs) + 0.03 * sin(sx * 51.0 + gs * 1.7);
            float stroke = AABand(y - 1.05 - wave, 0.008, fp) * Cover(abs(sx - 0.3) - 0.3, fp);
            stroke = max(stroke, AABand(y - 0.93 + 0.08 * sx, 0.006, fp) * Cover(abs(sx - 0.25) - 0.22, fp));
            float3 ink = HashF(seed + 0.36) < 0.5 ? float3(0.04, 0.04, 0.05) : float3(0.55, 0.55, 0.52);
            alb = lerp(alb, ink, stroke * 0.85);
        }
    }
    else if (r.face == 3)
    {
        float grout = max(AAPeriodic(r.p.x, 0.15, 0.004, fp), AAPeriodic(r.p.z, 0.15, 0.004, fp));
        alb = float3(0.26, 0.24, 0.22) * (1.0 - 0.25 * grout);
    }
    else
    {   // whitewashed ceiling, sooty from matches flicked up into it
        alb = float3(0.52, 0.52, 0.49);
        float keep = DetailKeep(0.08, fp);
        float soot = keep > 0.0 ? 1.0 - smoothstep(0.05, 0.16, Cells(r.p.xz * 3.0 + seed * 11.0)) : 0.0;
        alb *= 1.0 - 0.6 * lerp(0.04, soot, keep);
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
        float fpT = FootprintAt(pixelM, camDist, tt, dir, float3(0, 0, -1));
        float dy = abs(q.y - tube.y);
        float sig = max(0.025, 0.7 * fpT);
        float glow = exp(-Sq(dy / sig)) * (0.025 / sig) * Cover(abs(q.x) - 0.6, fpT)
                   + 0.04 * exp(-dy / 0.25) * Cover(abs(q.x) - 0.9, fpT);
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
    return float3(0.72, 0.71, 0.67);                         // net lace (tyul)
}

// Full glass shading: reflection (through ShadeLit with a glass surface) + interior.
// The paired window's inner sash, traced. Panes from block_gen carry pane-local uv and their size as a negative
// panelSize. The inner sash is the outer one's twin, 45 mm further in, so its opening is the same rectangle: the
// view ray, carried to that plane, lands on the inner bead and stile wherever it leaves the rectangle. That gives
// true parallax (the inner bars slide out from behind the outer ones as the view turns) at any distance, with no
// geometry. Returns the sash coverage (0..1), filtered over the pixel footprint on the inner plane.
float GlassInnerSash(PixelIn pin, float3 dir, float pixelM)
{
    if (pin.panelSize.x >= 0.0) return 0.0;
    float2 size = -pin.panelSize;
    float2 q = pin.uv + dir.xy * (INNER_PANE_Z / dir.z);
    float2 outside2 = max(-q, q - size);
    float outside = max(outside2.x, outside2.y);
    float fp = pixelM * (1.0 + INNER_PANE_Z / max(dir.z, 0.2)) + 1e-4;
    return saturate(outside / fp + 0.5);
}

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
    float3 Nw = pin.Ng;
    // Size of one screen pixel on the glass, in metres: detail finer than this is faded to its
    // average, so curtain folds, lace and room detail don't turn into shimmering moire at a distance.
    float camDist = length(pin.wpos - g.cameraPos);
    float pixelM = camDist * (1.0 / max(g.screenSize.y, 1.0));

    // Grime on the outer pane: set 21's dust and smear mask, plus the margin a window collects at its beads, heaviest
    // on the bottom where rain dries (wooden_window_peeling_paint.jpg). Pane-local uv on block_gen's panes (the margin
    // needs the pane's edges), planar metres elsewhere. Each window is cleaned on its own schedule.
    bool paired = pin.panelSize.x < 0.0;
    float2 paneSize = paired ? -pin.panelSize : 1e3;
    float2 gq = pin.uv;
    float edge = min(min(gq.x, paneSize.x - gq.x), paneSize.y - gq.y);
    float margin = paired ? max(exp(-max(gq.y, 0.0) / 0.05), 0.5 * exp(-max(edge, 0.0) / 0.02)) : 0.0;
    float cleaned = lerp(0.35, 1.0, HashF(pin.seed + 0.77));
    float grime = saturate(TexSetHeight(TEXSET_GLASS_GRIME, gq / GLASS_GRIME_TILE + pin.seed * 7.0) * 0.45 + 0.45 * margin)
                * cleaned;

    // Reflection: dielectric, near-mirror, blurred and dimmed where the glass is dirty. Also catches lamp highlights.
    // No sun: it stands behind overcast, and the sky picture mirrored here already holds what of it comes through. The
    // directional sun is the light of that whole bright region gathered into a 0.27 degree disc: right for shading a wall,
    // but a mirror showed the disc itself, a white glare with the grime in it, where the sky has only cloud.
    Surface gs = DefaultSurface();
    gs.albedo = 0.0; gs.rough = lerp(0.05, 0.30, grime); gs.f0 = 0.04; gs.N = Nw; gs.occl = pin.ao;
    float3 refl = ShadeLit(gs, pin.wpos, pin.Ng, V, 0.0) * (1.0 - 0.12 * grime);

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
    float3 lampCol = LAMP_2700K;
    int roomType = -1;
    bool lit = false;
    bool loggia = (pin.flags & VF_LOGGIA) != 0u;
    float roomSeed = loggia ? pin.seed + 0.5 : pin.seed;     // the balcony door opens into a different room
    if ((pin.flags & VF_STAIRWELL) != 0u)
    {
        interior = ShadeStairwell(o, dir, pin.seed, skyAmb, pixelM, camDist);
        lightLevel = STAIR_TUBE_I * 0.25 * ((g.flicker.w > 0.5 || HashF(pin.seed + 0.71) < 0.125) ? g.flicker.x : 1.0);
    }
    else
    {
        bool hero = (pin.flags & VF_HERO) != 0u;
        float lampScale = (pin.flags & VF_GLASS_LIT) != 0u ? 1.0 : 0.0;
        if (hero) lampScale = max(lampScale, saturate(g.heroWindowOn));
        RoomStyle st = PickRoom(roomSeed, halfWinW, loggia, hero);
        // the hero room never holds the figure: shift its seed off the figure draw
        float flatSeed = hero && HashF(roomSeed + 0.37) < FIGURE_CHANCE ? roomSeed + 0.25 : roomSeed;
        InteriorOut io = ShadeFlat(o, dir, flatSeed, lampScale, skyAmb, st, pixelM, camDist);
        interior = io.radiance;
        lightLevel = io.lightLevel;
        lampPos = io.lampPos;
        lampI = io.lampI;
        lampCol = io.lampCol;
        roomType = io.type;
        lit = lampScale > 0.0;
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
            float ew = max(0.01, 0.5 * footprint);
            cover = (1.0 - smoothstep(edgeL - ew, edgeL + ew, q.x + sway)) + smoothstep(edgeR - ew, edgeR + ew, q.x + sway);
            cover = saturate(cover);
            opac = 0.86 + 0.1 * fold;
        }
        // lit from behind by the room, faintly from the front by the dusk sky
        float3 back = 0;
        if (lampI > 0.0)
            back = lampCol * lampI / max(dot(lampPos - q, lampPos - q), 0.3) * 0.55;
        else
            back = lightLevel.xxx * 0.4;
        float shading = 0.8 + 0.2 * fold;
        float3 curtainRad = cc * (back * (sheer > 0.5 ? 0.45 : 0.6) + skyAmb * 0.35) * shading;
        interior = lerp(interior, curtainRad, cover * opac);
    }

    // Jars, plants and bottles on the inner sill, silhouetted against the lit room.
    if (hasWin && lit && roomType >= 0 && HashF(roomSeed + 0.27) < (roomType == ROOM_KITCHEN ? 0.85 : 0.45))
    {
        float3 sillCol;
        float sillFp = pixelM / max(dir.z, 0.2);
        float cov = SillClutter(o, dir, roomSeed, roomType, halfWinW, sillFp, interior, lampCol, lampI, skyAmb, sillCol);
        interior = interior * (1.0 - saturate(cov)) + sillCol;   // sillCol is premultiplied by coverage
    }

    // Paired sashes: the room is seen through a second pane, the inner sash's bars cross it (dark against a lit
    // room, a dim painted frame by day, lit only by daylight through the outer pane), and the inner pane adds its
    // own reflection, which reaches the eye through the outer pane twice.
    float innerCov = GlassInnerSash(pin, dir, pixelM);
    float3 sashRad = ((pin.flags & VF_STAIRWELL) != 0u ? INNER_SASH_STAIRS : INNER_SASH_PAINT) * skyAmb * 0.55 * GLASS_TRANSMIT;
    // dust on the inner pane, carried to its plane like the sash, so it shifts against the outer pane's grime
    float2 iq = gq + dir.xy * (INNER_PANE_Z / dir.z);
    float innerDust = paired ? TexSetHeight(TEXSET_GLASS_GRIME, iq / GLASS_GRIME_TILE + pin.seed * 7.0 + 0.5) * cleaned : 0.0;
    interior = paired ? lerp(interior * GLASS_TRANSMIT * (1.0 - 0.25 * innerDust) + skyAmb * 0.03 * innerDust,
                             sashRad, innerCov) : interior;
    refl += paired ? refl * GLASS_TRANSMIT * GLASS_TRANSMIT * (1.0 - innerCov) : 0.0;

    float NoV = saturate(dot(Nw, V));
    float F = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
    float3 dust = skyAmb * (0.012 + 0.03 * grime) * (1.0 + 3.0 * (1.0 - NoV) * (1.0 - NoV));   // forward scatter off the film, strongest at grazing
    return refl + (1.0 - F) * GLASS_TRANSMIT * interior + dust;
}

#endif
