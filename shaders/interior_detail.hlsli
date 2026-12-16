// interior_detail.hlsli - small building blocks for the interior-mapped rooms: footprint-aware
// anti-aliasing helpers, a box intersector for furniture, faded wallpaper, wall carpets, sill
// clutter (jars, pot plants, bottles) and the rare still figure. Included by interior.hlsli.
//
// Every pattern here takes `fp`, the size of one screen pixel on the surface in metres. Edges are
// box-filtered over that width and periodic detail blends to its average once it gets finer than
// a pixel, so nothing shimmers when the camera moves.
#ifndef STALWART_INTERIOR_DETAIL_HLSLI
#define STALWART_INTERIOR_DETAIL_HLSLI

// ---- anti-aliasing helpers --------------------------------------------------------------
// Coverage of a shape from its signed distance (negative inside), filtered over the footprint.
float Cover(float sd, float fp) { return saturate(0.5 - sd / max(fp, 1e-4)); }

// Exact box filter of the band |d| < hw over a pixel of width fp.
float AABand(float d, float hw, float fp)
{
    float h = 0.5 * max(fp, 1e-4);
    return saturate((min(hw, d + h) - max(-hw, d - h)) / (2.0 * h));
}

// Lines of half-width hw centred on multiples of P; fades to the mean coverage when P nears a pixel.
float AAPeriodic(float x, float P, float hw, float fp)
{
    float d = (frac(x / P + 0.5) - 0.5) * P;
    return lerp(AABand(d, hw, fp), 2.0 * hw / P, smoothstep(0.35 * P, 0.9 * P, fp));
}

// 1 while features of `size` metres are resolved, 0 once they are well under a pixel.
float DetailKeep(float size, float fp) { return 1.0 - smoothstep(0.25 * size, 0.75 * size, fp); }

float SdBox2(float2 p, float2 c, float2 hs)
{
    float2 d = abs(p - c) - hs;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}
float SdRoundBox2(float2 p, float2 c, float2 hs, float r) { return SdBox2(p, c, hs - r) - r; }
float SdCircle(float2 p, float2 c, float r) { return length(p - c) - r; }

// Point glow whose radius never drops below the footprint (energy kept), so far bulbs don't sparkle.
float PointGlowAA(float3 o, float3 dir, float tMax, float3 lp, float radius, float fp)
{
    float rr = max(radius, 0.8 * fp);
    return PointGlow(o, dir, tMax, lp, rr) * Sq(radius / rr);
}

// ---- furniture box ----------------------------------------------------------------------
// Ray vs. axis-aligned box in room space; replaces the hit when the box is nearer.
bool HitBox(float3 o, float3 dir, float3 bmin, float3 bmax, inout RoomHit r)
{
    float3 dsafe = float3(abs(dir.x) < 1e-4 ? 1e-4 : dir.x, abs(dir.y) < 1e-4 ? 1e-4 : dir.y, max(dir.z, 1e-4));
    float3 inv = 1.0 / dsafe;
    float3 t0 = (bmin - o) * inv;
    float3 t1 = (bmax - o) * inv;
    float3 tn3 = min(t0, t1);
    float3 tf3 = max(t0, t1);
    float tn = max(max(tn3.x, tn3.y), tn3.z);
    float tf = min(min(tf3.x, tf3.y), tf3.z);
    if (tn > tf || tn <= 0.0 || tn >= r.t) return false;
    r.t = tn;
    r.p = o + dir * tn;
    if (tn == tn3.x)      r.n = float3(dsafe.x > 0.0 ? -1.0 : 1.0, 0, 0);
    else if (tn == tn3.y) r.n = float3(0, dsafe.y > 0.0 ? -1.0 : 1.0, 0);
    else                  r.n = float3(0, 0, -1);
    r.face = 5;
    return true;
}

// ---- wallpaper and carpets --------------------------------------------------------------
float3 WallpaperColor(float2 c, float seed, float fp)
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
    {   // stripes: wide band + hairline, both box-filtered
        m = AAPeriodic(c.x - 0.112, 0.21, 0.021, fp) * 0.7 + AAPeriodic(c.x - 0.1785, 0.21, 0.0032, fp) * 0.6;
    }
    else if (style < 0.6)
    {   // lozenges on a half-drop grid
        float2 q = c / float2(0.13, 0.17);
        q.x += floor(q.y) * 0.5;
        float2 f = abs(frac(q) - 0.5);
        float sd = (f.x + f.y * 0.8 - 0.19) * 0.13;
        m = lerp(Cover(sd, fp), 0.09, smoothstep(0.025, 0.07, fp));
    }
    else if (style < 0.85)
    {   // blotchy "floral" sprigs
        float keep = DetailKeep(0.06, fp);
        float sprig = keep > 0.0 ? (1.0 - smoothstep(0.18, 0.26, Cells(c * float2(7.0, 6.0) + seed * 13.0))) : 0.0;
        m = lerp(0.12, sprig * 0.8, keep) + AAPeriodic(c.x - 0.15, 0.3, 0.003, fp) * 0.3;
    }
    else
    {   // plain distemper paint
        m = (VNoise(c * 3.0) - 0.5) * 0.3;
    }
    float3 col = lerp(base, ink, saturate(m));
    col = Fade(col, 0.3) * lerp(0.85, 1.05, VNoise(c * 0.9 + seed * 7.0)); // sun-faded, patchy
    col = lerp(col, float3(0.16, 0.10, 0.06), Cover(c.y - 0.09, fp));     // skirting board
    return col;
}

// Hand-knotted style wall carpet: field colour, a diamond lattice of medallions, a wide border.
float3 WallCarpet(float2 c, float2 lo, float2 hi, float seed, float fp, out float mask)
{
    float2 ctr = 0.5 * (lo + hi);
    float2 hsz = 0.5 * (hi - lo);
    float sd = SdBox2(c, ctr, hsz);
    mask = Cover(sd, fp);
    float pal = HashF(seed + 0.47);
    float3 field  = pal < 0.6 ? float3(0.30, 0.055, 0.045) : (pal < 0.85 ? float3(0.07, 0.08, 0.17) : float3(0.22, 0.13, 0.06));
    float3 motif  = pal < 0.6 ? float3(0.10, 0.06, 0.05)   : (pal < 0.85 ? float3(0.30, 0.08, 0.06) : float3(0.08, 0.12, 0.10));
    float3 border = float3(0.36, 0.25, 0.10);
    float2 q = (c - lo) / (hi - lo);
    float2 r = abs(q - 0.5) * float2(6.0, 5.0);
    float grad = 6.0 / (hi.x - lo.x) + 5.0 / (hi.y - lo.y);          // lattice units per metre
    float lat = (abs(frac(r.x + r.y) - 0.5) - 0.12) / grad;
    float med = lerp(Cover(lat, fp), 0.24, smoothstep(0.03, 0.08, fp));
    float3 col = lerp(field, motif, med * 0.85);
    float inside = -sd;                                               // metres in from the edge
    float bord = AABand(inside - 0.10, 0.07, fp);
    float pile = lerp(0.5, VNoise(c * 9.0 + seed * 3.0), DetailKeep(0.1, fp));
    col = lerp(col, border, bord * (0.55 + 0.35 * pile));
    col = lerp(col, motif * 0.8, AABand(inside - 0.015, 0.015, fp)); // dark outer fringe
    return col * lerp(0.9, 1.05, pile);
}

// ---- sill clutter -----------------------------------------------------------------------
// Jars, pot plants and bottles standing on the inner sill, a few centimetres behind the glass.
// Returns coverage; `col` is their radiance (mostly silhouettes against the lit room, jars glow).
float SillClutter(float3 o, float3 dir, float seed, int roomType, float halfWinW, float fp,
                  float3 behind, float3 lampCol, float lampLevel, float3 skyAmb, out float3 col)
{
    col = 0;
    const float SILL_Z = 0.06;
    float t = SILL_Z / dir.z;
    float3 q = o + dir * t;
    float y = q.y - SILL_HEIGHT;
    if (y < -0.01 || y > 0.5) return 0.0;
    float density = roomType == 2 ? 0.8 : 0.4;
    float cov = 0.0;
    float slots = 4.0;
    float span = max(2.0 * halfWinW - 0.24, 0.3);
    float3 front = skyAmb * 0.35 + lampCol * lampLevel * 0.012;   // faint light on the street side
    [unroll] for (int i = 0; i < 4; ++i)
    {
        float hs = seed + 1.3 + float(i) * 0.173;
        if (HashF(hs) > density) continue;
        float cx = -0.5 * span + span * (float(i) + 0.25 + 0.5 * HashF(hs + 0.01)) / slots;
        float kind = HashF(hs + 0.02);
        float2 p = float2(q.x - cx, y);
        float sd;
        float3 c;
        if (kind < (roomType == 2 ? 0.55 : 0.25))
        {   // glass jar (pickles, compote, a tea mushroom), with a tin lid
            float w = lerp(0.045, 0.065, HashF(hs + 0.03));
            float h = lerp(0.10, 0.22, HashF(hs + 0.04));
            sd = SdRoundBox2(p, float2(0.0, 0.5 * h), float2(w, 0.5 * h), 0.02);
            float th = HashF(hs + 0.05);
            float3 tint = th < 0.4 ? float3(0.45, 0.55, 0.18) : (th < 0.7 ? float3(0.55, 0.12, 0.10) : float3(0.60, 0.42, 0.15));
            float fill = Cover(p.y - h * lerp(0.6, 0.9, HashF(hs + 0.06)), fp);
            c = lerp(behind * 0.8, behind * tint * 0.55, fill) + front * 0.2;
            c = lerp(c, front * 0.5 + behind * 0.05, AABand(p.y - h + 0.012, 0.012, fp)); // lid
        }
        else if (kind < 0.85)
        {   // pot plant: clay pot and a rounded clump of leaves (geranium, aloe, tradescantia)
            float pw = lerp(0.045, 0.07, HashF(hs + 0.07));
            float ph = lerp(0.08, 0.12, HashF(hs + 0.08));
            float sdPot = SdBox2(p, float2(0.0, 0.5 * ph), float2(pw - 0.15 * (ph - p.y) * 0.3, 0.5 * ph));
            float lr = lerp(0.07, 0.13, HashF(hs + 0.09));
            float sdLeaf = min(SdCircle(p, float2(0.0, ph + lr * 0.8), lr),
                           min(SdCircle(p, float2(-0.6 * lr, ph + lr * 0.45), lr * 0.7),
                               SdCircle(p, float2(0.65 * lr, ph + lr * 0.55), lr * 0.65)));
            // leafy edge only while it can be resolved
            sdLeaf += (VNoise(p * 60.0 + hs * 17.0) - 0.5) * 0.02 * DetailKeep(0.04, fp);
            sd = min(sdPot, sdLeaf);
            float3 potCol = HashF(hs + 0.11) < 0.6 ? float3(0.30, 0.13, 0.07) : float3(0.45, 0.44, 0.40);
            float3 leafCol = float3(0.05, 0.11, 0.04);
            c = lerp(leafCol, potCol, Cover(sdPot - sdLeaf, fp)) * front * 2.0
              + leafCol * behind * 0.08;                                     // light through the leaves
        }
        else
        {   // bottle (kefir, milk, an empty one waiting to be returned)
            float bw = 0.035;
            float bh = lerp(0.16, 0.22, HashF(hs + 0.12));
            sd = min(SdRoundBox2(p, float2(0.0, 0.5 * bh), float2(bw, 0.5 * bh), 0.012),
                     SdBox2(p, float2(0.0, bh + 0.035), float2(0.012, 0.04)));
            float3 glassCol = HashF(hs + 0.13) < 0.5 ? float3(0.22, 0.30, 0.12) : float3(0.62, 0.62, 0.58);
            c = behind * glassCol * 0.5 + front * 0.15;
        }
        float a = Cover(sd, fp) * (1.0 - cov);
        col += c * a;
        cov += a;
    }
    return cov;
}

// ---- the rare figure --------------------------------------------------------------------
// A person standing still in the room, seen as a backlit silhouette. Feet at y = 0, height h.
float FigureSD(float2 p, float h, float build)
{
    float head = SdCircle(p, float2(0.0, h - 0.115), 0.1);
    float neck = SdBox2(p, float2(0.0, h - 0.24), float2(0.05, 0.06));
    float sy = h - 0.30;                                         // shoulder line
    float yy = clamp(p.y, 0.0, sy);
    float hw = lerp(0.14, 0.215 * build, smoothstep(0.7, sy, yy)); // narrow at the legs, wide at the shoulders
    float body = max(abs(p.x) - hw, max(p.y - sy - 0.04, -p.y));
    body = max(body, length(float2(max(abs(p.x) - hw + 0.06, 0.0), max(p.y - sy + 0.02, 0.0))) - 0.07);
    return min(head, min(neck, body));
}

#endif
