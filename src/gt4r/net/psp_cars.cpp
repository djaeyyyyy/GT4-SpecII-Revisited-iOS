#include "gt4r/net/psp_cars.h"

#include <algorithm>

namespace gt4r::net {

namespace {

// `gt4tool car-digests <disc> all` of Spec II v1.10 and of it with the patch (v1.0.1): the cars whose lines differ, sorted.
// The other 742 are alike.
constexpr std::string_view kCars[] = {
    "arist_30v_91", "arist_v300_00", "arist_v300_vertex_00", "atenza_5hb_n1_01", "civic_r_eu_01", "corvette_zr1_09",
    "corvette_zr1_09_sp_color", "countach_25th_88", "countach_lp400_74", "countach_lp400_74_sp_color", "enzo_ferrari_02",
    "enzo_ferrari_02_sp_color", "f2007_07", "furai_concept_08", "gt_by_citroen_08", "gt_by_citroen_08_sp_color",
    "gtr_specv_09", "gtr_specv_09_sp_color", "hsr2_concept_89", "lantis_coupe_r_93", "lutecia_renaultsport_20_02",
    "lutecia_sport_v6_01", "lutecia_sport_v6_2_03", "pescarolo_c60_05", "r8_lms_09", "r8_lms_ps_color_09", "r8_oreca_05",
    "roadster_j_lim2_93", "rx7_a3_90", "rx7_gt_lim_85", "slr_mclaren_03", "soarer_25gtt_97", "veyron_16_4_09",
    "veyron_16_4_09_sp_color", "z_tmv_lm_01",
};
static_assert(std::is_sorted(std::begin(kCars), std::end(kCars)));

} // namespace

bool psp_patch_car(std::string_view label) { return std::binary_search(std::begin(kCars), std::end(kCars), label); }

} // namespace gt4r::net
