#pragma once

// Spec II's "PSP cars" patch online: every Spec II disc races every other (net/identity.h), and the cars that are not the same on
// a disc with the patch and one without it race only when every player has the patch (or, of those on both, when nobody has).

#include "gt4r/base/types.h"

#include <string_view>

namespace gt4r::net {

// Which Spec II disc a player has, in its record (lobby.h).
enum class SpecIIDisc : u8 { None = 0, Plain = 1, PspCars = 2 };

// The patch's cars: its 33 own, and the two it changes (hsr2_concept_89, slr_mclaren_03).
bool psp_patch_car(std::string_view label);

} // namespace gt4r::net
