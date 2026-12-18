# Alignment with the product review (strengths / weaknesses list)

Status of every item in the review, as of this build. "Verified" = run on the PC against the sample clips or unit-tested; "Built, unverified" = written but never run on a phone.

| Review item | Status in this build |
|---|---|
| Neural tracker + true super-resolution | **Not built.** Needs a trained model and a mobile inference runtime; the tracker is still classical (now with a pyramid: lock 71% -> 96% on the bike clip). Super-res is still edge-aware sharpening and is labelled Partial. |
| Classification robustness / soft blending | **Partly built.** Bayesian confidence is computed; below 75% category effects are scaled down (R17). Not added: more classes. Thresholds tuned on three clips only. |
| Pass-1 memory pressure on long 4K clips | **Checked, no change needed yet.** One Pass 1 record is 300 bytes: a 20 minute 30 fps clip is about 11 MB. Pass 1 works on a small proxy, so resolution does not multiply it. The real long-clip risks (decoder buffers, ring depth) are not measured on a phone. |
| iOS parity | **Not built.** The project is Android-only (MediaCodec, NDK). The C++ engine is portable; the decoder, encoder and UI are not. |
| Captions quality / languages / model download | **Not changed.** Tiny English model only. |
| Visible "what it decided" UI | **Already there** (doing list, pills, opener ranking with reasons, notes, classification confidence is shown under the doing list). |
| Failure recovery and messaging | **Built (R15)**, unverified on a phone. |
| Audio chain reliability on real phone audio | **Partly verified** on one real speech track plus synthetic noise / wind. Multiple speakers, street noise and wind on real recordings are untested. |
| Multi-clip robustness | **Unchanged.** Items stay Partial. Two-clip colour matching was improved and measured. |
| Hook ranker + picking / preview | **Built**: three ranked openers with reasons, tap to rebuild. No inline preview of each candidate. |
| Style DNA / recipe sharing | **Built, unverified on a phone**: copy / paste look code and recipe (CRC-checked, version byte). Not one-tap share-sheet. |
| Thermal / device matrix profiling | **Not done**; needs real devices. |
| Export presets, size verification | **Built (R16)**: real file size is checked against the target with a re-export option. |
| One-click that stays controllable | **Built**: Adjust drawer, Undo, taste learner, opener picks, reveal switch. "Re-direct with a different intent" is not built. |
| Before/after reveal | **Built** as a wipe at the start of the export. Live in-app before/after slider already existed; the reveal is not yet educational (no labels beyond BEFORE / AFTER). |
| Honest Specs surface in the product | **Already in the About sheet**; section renamed to "Newer items and what is still open". |
| Music bed + ducking quality | **Not changed** (the Nash J/L-cut solver exists in the library, unused by the edit). |
| Classical CV limits (tracker, eraser) | Tracker improved, still classical; eraser still blemish / dust only. Both labelled Partial. |
| Generative / trend surface, onboarding, retention | **Not built.** Product decisions, not engine work. |

Bugs fixed in this pass: leftover debug hook removed; unused-variable warnings; error codes were not set on most failures (every error now has a code); the style-clone error format was kept unchanged on purpose.
Memory / undefined-behaviour check: the whole engine was run under AddressSanitizer + UBSan on the bike, garden, talking-head, two-clip and simulated variable-frame-rate runs with no errors reported.
