// hung_cloth.h - washing on a line: one generator for the balconies (facade_life.cpp) and the courtyard's drying
// poles (scenery_life.cpp). The pegs and folds come from shared/cloth_shared.h, which the cloth shader reads too.
#pragma once
#include "geometry/facade_life.h"
#include <functional>

namespace sw::geo {

enum class Washing { Sheet, Towel, Pillowcase, Shirt, Trousers, Sock, Small };

struct HungSpec
{
    Washing kind = Washing::Sheet;
    float w = 0.5f, len = 0.7f;   // the cloth's own size: metres across and down from the line
    float maxLen = 1.0f;          // nothing hangs lower than this below the line
    float seed = 0;               // MAT_CLOTH seed: picks folds, pegs and cut as well as the dye
    V3 side;                      // horizontal unit normal of the front face
    float lineRadius = 0.002f;
    float wind = 1.0f;            // wind speed at the line (m/s)
    float roomFront = 1.0f, roomBack = 1.0f;   // free depth on either side of the line (m)
    float cell = 0.05f;           // target mesh spacing across (m); above 0.1 the outlines and pegs are simplified too
    float rowAspect = 1.9f;       // row spacing over column spacing: folds run down the cloth, so rows may be sparse
};

// Hangs one piece from the line's arc length s0 on, which runs along +u of the cloth. lineAt(s): the line's centre.
// Uses the builder's current flags; sets its material and seed. Emits the cloth (both faces) and its pegs.
LaundryCloth HangPiece(MeshBuilder& b, const std::function<V3(float)>& lineAt, float total, float s0, const HungSpec& spec);

inline constexpr float kRackCord = 0.0022f;   // radius of the loggia racks' cords (m)

// A cord sagging between two points: the one curve behind the racks in block_gen.cpp and what hangs on them.
std::vector<V3> CordPoints(V3 a, V3 b, float sag, int segments);

} // namespace sw::geo
