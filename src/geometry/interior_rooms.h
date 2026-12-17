// interior_rooms.h - the two modelled rooms of the hero flat (interior track, private header).
#pragma once
#include "geometry/interior_parts.h"

namespace sw::geo::interior {

struct RoomResult
{
    V3 lamp;            // light centre (block-local)
    float lampDrop = 0; // ceiling to light centre
};

// Kitchen (rooms[0]): shell, work wall (gas stove, cabinets, sink, refrigerator, wall cupboards), table with
// stools, radiator and pipes, gas riser and meter, window board with jars and plants, curtains, lamp.
RoomResult BuildKitchen(Kit& k, const FlatPlan& plan, const Config& cfg);
// Living room (rooms[1]) behind the loggia: shell, sofa-bed under a wall carpet, wall unit with TV,
// crockery and books, armchair, rug, radiator, curtains and tulle, chandelier.
RoomResult BuildLiving(Kit& k, const FlatPlan& plan, const Config& cfg);

} // namespace sw::geo::interior
