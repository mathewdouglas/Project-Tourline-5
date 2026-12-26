# Plan: finished car parts kept between pictures

Status: planned for 0.8.8 (user, 2026-12-26), not for 0.8.7. Work: branch `feature/0.8.8-kept-cars`. Steps A and B work (first numbers in the log).
Open: whether step C (the looser rule) may be used; the user has not said. Numbers and how they were made: `progress-gt5.md`, 2026-12-26.

## Why

A car part's vertices are in the car's own space. Most parts make the same vertices again in the next picture; the
camera only decides which triangles are left out. The PS3 had to do it again each time (no memory to keep them, no room
for hidden triangles). A PC does not.

| Crowded Monza, 1080p | Share of the car work that repeats | The most it can give (FPS) |
| --- | ---: | ---: |
| 01.04, exact repeats | 51% | +6.9% (tested with 45%) |
| 01.04, looser rule | 88% | +14.3% (tested with 85%) |
| 02.11, exact repeats | 53% | +5.3% (tested with 45%) |
| 02.11, looser rule | 85% | +10.4% (tested with 85%) |

The limit is too good to be reached: in that test the parts were not drawn at all, so the walker, the replay and the
graphics card had less to do as well. A real version still draws them, looks each part up, and gives the graphics card
the hidden triangles too. gt5-recomp reports 9% less time a picture for its version (02.11, High Speed Ring, 16 cars).

**The looser rule** rounds the blend between two levels of detail to steps of 1/32 and compares the matrices to 2e-4.
It changes vertices slightly while a car changes its level of detail, so it is not bit-exact and needs the user's word.

## How (after gt5-recomp's `native_carkeep.h`, MIT; notice in `third_party_notices/`)

1. **Memory:** an address range of our own, 64 to 256 MB, taken piece by piece, that the RSX side can read at an I/O
   offset the game does not use. The walker, the vertex cache and ray tracing then read a kept part like any other.
   A piece is used again only when no draw has named it for 8 pictures. Use and giving away meet in one atomic word.
2. **Key:** 128 bits over the job's program, attribute names, blend, matrices and mesh data. Not in it: camera, the
   car's place, occluders, output addresses.
3. **Second sighting in a later picture:** run the job without its triangle cull (ops `0x25`, `0x2C`), copy vertices and
   all triangles to the memory.
4. **After that:** write only the draw. Then hand the input buffer back (op `0x1F`); without it the lanes stop, as the
   first run of the limit test showed.
5. **The part's box decides:** off the screen, or wholly behind one occluder: a draw of nothing. Wholly between the near
   and far plane: the kept draw. Across a plane, or two-sided: the job as it always was.
6. **Back faces:** the job's rule depends on the pass (a mirror turns it round) and need not match the game's cull state.
   The draw has to carry the rule to the walker. This needs one more cull state on some pipelines: check that it adds
   no shader rebuild and how many pipelines it adds.

## Order

- **A. Exact repeats, compare only:** the job runs as always, and what would have been drawn is compared with it, on
  recorded jobs and then live. 0 different before anything is drawn from the memory.
- **B. Exact repeats, drawn.** Shots of mirror, cockpit, reflections and dealership, with ray tracing on and off; then
  on and off within one race, three races per version.
- **C. The looser rule:** dropped on 2026-12-27 by the user's decision, exact only. Its code (`GT5P_CAR_KEEP_NEAR`) is gone.
- **D. Without starting the job at all,** by the addresses of its input. Saves the job manager's part and the loading
  too. Largest risk: memory behind an address that has changed.

Each step stands on its own and can be the last one. Switch: `GT5P_CAR_KEEP` (`0`: as before).

## Dropped

Beginning with the parts without a camera (simple shapes for shadow maps): nearly all repeat, but they are 3 to 4% of
the car work.
