// The 32 depth slices are linear: over a far plane of kilometers, they would all but stop telling
// lights apart by depth. Whatever is past this shares the last slice. Same as in cluster_builder_rd.h.
#define CLUSTER_MAX_DEPTH 512.0
#define CLUSTER_COUNTER_SHIFT 20
#define CLUSTER_POINTER_MASK ((1 << CLUSTER_COUNTER_SHIFT) - 1)
#define CLUSTER_COUNTER_MASK 0xfff
