// AutoDirector + Master Conflict & Budget Arbitrator (Engine 2). Reads only the Pass 1 summary, never pixels.
#pragma once
#include <string>
#include <vector>

#include "analyser.h"

namespace oc {

enum PillId : int {
  PILL_9X16 = 0, PILL_BOKEH, PILL_KEEP_PAUSES, PILL_BEATSYNC, PILL_FILM35, PILL_DRONE, PILL_SUNBEAMS, PILL_CAUSTICS,
  PILL_STROBE, PILL_SHOCKWAVE, PILL_HOOK15, PILL_HL30, PILL_FULL, PILL_COUNT
};

struct Direction {
  std::string category;                 // "Talking head", "Walking / handheld", ...
  std::vector<std::string> doing;       // human readable list of what One-Click Enhance will do
  std::vector<int> pills;               // 3-4 optional contextual pills
  FxParams fx;
};

// captions = the user's caption switch (ON by default): captions are added to any footage that contains speech.
Direction autoDirect(const Summary& s, float budget, bool captions = true);
const char* pillLabel(int id);
// Toggles a pill and re-arbitrates. `on` pills stay in `active` (bit set) so they can be re-applied after a re-direct.
void applyPills(FxParams& fx, unsigned activeMask, const Summary& s);
// One defocus effect per segment, a single colour/geometry path, heavy effects shed on a low budget, exclusive looks.
void arbitrate(FxParams& fx, const Summary& s, float budget);
// Startup benchmark: 1.0 = fast phone, 0.3 = slow. Runs ~40 ms.
float benchmarkScore();

}  // namespace oc
