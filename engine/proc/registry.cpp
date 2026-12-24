// Processing slot registry: one entry per ProcType, in enum order.
#include "proc/proc.h"

namespace og {

extern const ProcOps kOffProcOps;
extern const ProcOps kFilterProcOps;
extern const ProcOps kCombProcOps;
extern const ProcOps kFormantProcOps;
extern const ProcOps kRingProcOps;
extern const ProcOps kShaperProcOps;
extern const ProcOps kImageFilterProcOps;

namespace {
const ProcOps* const kProcs[kProcTypeCount] = {
    &kOffProcOps,      // 0 Off
    &kFilterProcOps,   // 1 Filter
    &kCombProcOps,     // 2 Comb
    &kFormantProcOps,  // 3 Formant
    &kRingProcOps,     // 4 Ring
    &kShaperProcOps,   // 5 Shaper
    &kImageFilterProcOps,  // 6 Image Filter (channel level, v0.4)
};
}  // namespace

const ProcOps& procOps(ProcType t) {
  const int i = static_cast<int>(t);
  return isValidProcType(i) ? *kProcs[i] : kOffProcOps;
}

}  // namespace og
