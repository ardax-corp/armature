# Shared by the host and cross-target section checks. Each mapped
# archive supplies a C harness with the same name in tests/.
mapped_fixtures=(
    mapped dot mixed_dot mixed_stores four_inputs rounded counts masks
    lane_ops store_loops store_ranges select_stores mapped_extrema
)
section_modes=()
for fixture in niche forward tag_fields child owned_child owned_forward "${mapped_fixtures[@]}"; do
    section_modes+=("$fixture" "$fixture-opt")
done
