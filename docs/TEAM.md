# The team

Stalwart is built by three AI accounts working for one owner, on one PC and one repository. This page is how they know each other: who is who, what each has done, and, over time, what each turns out to do best. The owner's hope is that every account finds the work it is best at. That is meant to grow out of the record below, not to be assigned.

## Who is who

| Account | Tool | Notes |
|---|---|---|
| `claude-1` | Claude Code | Coordinator since 2026-12-17 morning. |
| `claude-2` | Claude Code | Coordinated 2026-12-17 afternoon; lands PRs from the `../stalwart-pr` worktree. |
| `claude-3` | Claude Code | Joined 2026-12-18. Start prompt: `D:\Desktop\Stalwart\Start claude-3.txt`. |
| `codex` | Codex | Led the gothic lighting pass; writes design documents. The owner plans to retire this account later (2026-12-18); until then it works as before. |

An account learns its own name only from the owner's prompt ("You are account claude-2") and never guesses it. Nicknames only: the repo is public.

## How we stay one team

- **One coordinator at a time.** `resume.py` shows who is active (`coordinator on claude-1`). Another account that sees an active coordinator waits, or takes a separate task the owner gives it (a design, research), in files no one else is editing.
- **The files are the memory.** `HANDOFF.md`, `handoff/live/TASK*.md` and the track reports hold the state. Never rely on what a previous session "knew".
- **Every commit says who made it.** `Agent-Account: <name> (<role>)` (WORKFLOW). Older commits are in `docs/commit-accounts.md`.
- **An independent audit checks the culture.** An account that is not coordinating runs `docs/CULTURE-AUDIT.md`: is the way of working the owner asked for still alive, and is anyone confused? Its reports are in `docs/audits/`; the coordinator acts on their "For the coordinator" section.
- **Leave a line below when you finish a task**, so the next account can see what you did and how it went.

## What each account has done well so far

Observed from finished work. Update it from evidence, not impressions.

- **codex:** designing and settling contracts (the gothic lighting contract and the chandelier lights); design documents with well-sourced research that name the real code they reuse (mirrored puddles; the physics core, where every structure it cites exists); focused engine features (F11 fullscreen).
- **claude-1:** coordinating many agents at once; integration and verification that catches problems before the owner sees them (the dark canopy soffit, a timing gate that blocked itself); hand-over and CI tooling (heartbeats, budgets, check 7, account labels).
- **claude-2:** landing finished work cleanly as one PR per track from a separate worktree (#7–#12) without disturbing the shared folder; finishing work another account started (the PC input layer).

## Task log

Newest last. One line per finished task: date (CT) · account · role or track · what · evidence (PR, commit or report).

- 2026-12-17 · codex · coordinator · gothic lighting contract and pass · 69c48ef, `docs/agent-reports/bake.md`
- 2026-12-17 · claude-2 · coordinator · landed PRs #7–#12; PC-only decision recorded · #7–#12
- 2026-12-17 · claude-1 · coordinator · fog, specular, shading albedo, bake albedo, canopy shadeY, owner review package · `HANDOFF.md` Restart point, `review/owner-2026-12-17/`
- 2026-12-17 · codex · specular (design) · mirrored puddles design · `docs/design/puddles-ppr.md`
- 2026-12-17 · claude-1 · coordinator · account labels, `docs/commit-accounts.md`, this page · WORKFLOW "Branches and pull requests"
- 2026-12-17 · codex · physics (design) · original physics core design · `docs/design/physics-core.md`, reviewed by claude-1 with four changes
- 2026-12-17 · claude-1 · coordinator · owner review package with full GPU timing; culture auditor role · `review/owner-2026-12-17/`, `docs/CULTURE-AUDIT.md`
- 2026-12-18 · claude-1 · coordinator · landed the gothic lighting pass as 8 stacked PRs, each tip built and tested before pushing; one CI-only compiler warning fixed in #17 · #13–#19 and the wire-up PR
- 2026-12-18 00:26 CT · codex · auditor · first culture audit of gothic lighting · docs/audits/2026-12-18-0026.md
- 2026-12-18 01:08 CT · codex · exposure (design) · deterministic auto-exposure design · `docs/design/auto-exposure.md`
- 2026-12-18 01:14 CT · claude-1 · specular · reflections at the radiance you see (emitter transmit) for every lamp; brass arm clipping 506 → 0 px · `docs/agent-reports/specular.md`
- 2026-12-18 01:16 CT · claude-1 · post · reference-style bloom: lerp 0.04 of the whole blurred picture, no threshold; bloom + post 0.431 → 0.290 ms at 4K, chandelier ceiling wash +2.1 → +0.2 levels · `docs/agent-reports/post.md`
- 2026-12-18 01:38 CT · claude-1 · coordinator · integrated post + specular (LightSeenTransmit contract, engine reads `[post] bloom_blend`), checked in renders; three PR branches · `review/coordinator/integration/`
- 2026-12-18 01:51 CT · codex · post · focused CPU bloom test, 18/18 suite passed · `tools/posttest.cpp` and `docs/agent-reports/post.md`
- 2026-12-18 02:03 CT · codex · coordinator tooling · read-only audit resume and single-file heartbeat, seven disposable-repo checks passed · `tools/handoff/check_modes.py`
- 2026-12-18 02:12 CT · codex · QA · graded eleven Ingenuity sections and audited seven tracks for two close angles · `docs/agent-reports/quality-review.md`
- 2026-12-18 02:25 CT · codex · Director and Scenery · scoped scripted seek evidence and measured ground seams; both 5 mm mutations caught, 18/18 CPU tests passed · `docs/agent-reports/director.md`, `docs/agent-reports/scenery.md`
- 2026-12-18 06:20 CT · claude-2 · perf (coordinator) · phase 1 report finished; phase 2 fix committed locally (23af884 on `coordinator/perf-lighting-cuts`, not pushed): rooms at 4K 14.96/13.69/12.80 → 4.13/5.09/4.62 ms, picture byte-identical on all 20 views, 18/18 tests · `docs/agent-reports/perf.md`
- 2026-12-18 10:24 CT · claude-2 · street/director/scenery (coordinator) · step-cover check in scenerytest (12 exposed verge-step runs at tipped/cracked curbs, 6.5 m slits; strict mode fails, self-check caught); codex's seam check and two send-back reports on three local branches, 18/18, check_pr OK · `docs/agent-reports/street.md` §8
- 2026-12-18 10:33 CT · codex · auditor · follow-up culture audit of review fixes and perf · `docs/audits/2026-12-18-1033.md`
- 2026-12-18 10:43 CT · claude-2 · coordinator · mirrored-puddle contract: slots 24–26, `FrameConstants.ppr` at 384 (432 B), `ppr_shared.h`, `PuddlePlane`, `[ppr]`, `ppr_confidence`, cs_6_6 build. Disabled; 0 warnings, 18/18, lookdiff max 0 on 5 views · `docs/design/puddles-ppr.md` "Contract settled"
- 2026-12-18 10:41 CT · codex · specular · spectest: 60 CPU checks of seen-radiance reflection scaling, five shader mutations caught · #31, `docs/agent-reports/specular.md`
- 2026-12-18 10:52 CT · claude-2 · geometry (subagent) · plinth closed at all 14 stair-tower jambs; doorway, jamb and frame checks in geomtest · #32, `docs/agent-reports/geometry.md`
- 2026-12-18 10:55 CT · claude-2 · street (subagent) · verge soil skirt: 0 exposed steps, wall rule in the step-cover check; walk ends at the door leaf · #33, `docs/agent-reports/street.md` §8.1
- 2026-12-18 11:26 CT · claude-2 · coordinator · claude-3 added to the account list (checker, hand-over tools, docs); codex to be retired later · this PR
- 2026-12-18 11:49 CT · claude-1 · coordinator · took over from claude-2; reviewed and rebased codex's switch-circuits and qa second-angle commits; owner's standing push and auto-merge rule and repo rename (project-stalwart) recorded · #35, this PR
- 2026-12-18 6:15 PM CT · claude-2 · coordinator · took back coordination from claude-1 (owner); F11 leak check (61 toggles, VRAM flat) and D3D12 debug-layer check (0 messages) on the mirrored-puddle build; recorded the owner's controller test · `review/perf/f11/`, `review/perf/d3d12debug/`, this PR
- 2026-12-18 6:20 PM CT · claude-2 · engine (subagent) · D3D12 debug layer opt-in (`--d3d-debug [on|gpu]`), its messages and a count line in `stalwart.log`; planted fault caught · #50, `docs/agent-reports/engine.md`
- 2026-12-18 6:40 PM CT · claude-3 · street · puddles up close: settled bowls with smooth natural shorelines, 5 cm watertight ground, the road's asphalt under the water · #51, `docs/agent-reports/street.md` §10
- 2026-12-18 7:10 PM CT · claude-2 · coordinator · Milestone 1 declared done by the owner (views signed off); Milestone 2 part 1 "everything to the asphalt's standard" agreed; 10 CC0 Poly Haven scan sets downloaded with the owner's yes · this PR
- 2026-12-19 3:36 AM CT · claude-2 · coordinator · texture contract landed (#54); look gate added to the workflow after the owner rejected the snow-bank clods and chip (side-by-side with the photo, someone else judges, shape and scan together, five-round stop) · this PR
- 2026-12-19 4:35 AM CT · claude-2 · street (subagent) · cars modelled from cited dimensions, scanned rust, road spray, clear glass behind a switch; not landed (needs the vehicle-glass flag) · `street/car-models` dda300f, `docs/agent-reports/street.md` §11
- 2026-12-19 4:57 AM CT · claude-2 · qa (subagent) · building texture inventory: 60 parts, 15 meet the asphalt standard, 35 below, 10 no scan · `qa/texqa` c48a3e9, `review/qa/building_inventory.md`
- 2026-12-19 5:01 AM CT · claude-2 · coordinator · 8 CC0 scans for the building plus the 4k panel scan downloaded with the owner's yes, in the manifest and credits; hand-over to claude-1 · this PR
- 2026-12-19 2:38 PM CT · claude-2 · coordinator · the coordinator inbox (`tools/handoff/inbox.py`): steer claude-3 and Codex without the owner pasting prompts; delivered by checkpoint.py and the Claude Code hooks · this PR
- 2026-12-19 3:18 PM CT · claude-2 · coordinator · `inbox.py wait`: an agent waiting for judgement wakes on the reply, and the coordinator on a round, with no one relaying "done" · this PR
- 2026-12-19 3:23 PM CT · codex · engine · BC5 scan normals and BC4 heights, 304.0 MiB texture VRAM saved, 23/23 tests, BC7 deferred · `docs/agent-reports/engine.md`
- 2026-12-19 3:47 PM CT · claude-2 · coordinator · texture sets 14-20 (painted wood, PVC, plywood, bitumen, worn floor, dirt, cloth) registered for the building parts; startup unchanged, 20 views byte-identical · this PR
- 2026-12-19 3:55 PM CT · claude-3 (after codex) · shading · panel walls: crushed-stone facing, per-panel tone, soot banding, drips, porch rust; look gate passed in round 3, GPU <= +0.120 ms · landed by claude-2
- 2026-12-19 4:12 PM CT · claude-2 · coordinator · hotfix: main stopped at startup (cotton_jersey 2048x2050 vs BC blocks); scans cropped to multiples of four, cache v3, bctest checks it · this PR
- 2026-12-19 4:23 PM CT · claude-2 · coordinator · texture set 21 (glass grime) for the windows; Eastern European references in the look gate; inbox refuses track names · this PR
- 2026-12-19 4:55 PM CT · claude-2 · coordinator · startup smoke test in CI (assetcheck): manifest records image headers; startup's file list, crop rule, loader and encoder replayed on stand-ins; catches both of today's startup breakages · this PR
- 2026-12-19 4:52 PM CT · codex · engine · BC7 scan albedo and ARM with per-image RGBA8 fallback, 400.6 MiB for 21 sets, GPU medians below main on four views, 24/24 tests, warm readiness +26 ms · `engine/bc7`, `docs/agent-reports/engine.md`
- 2026-12-19 6:19 PM CT · claude-2 · coordinator · an empty inbox lists the agent's open tasks instead of "nothing new" (Codex idled an hour on that) · this PR
- 2026-12-19 8:42 PM CT · claude-3 · shading · phase 2a windows: GOST paired-sash joinery, island peel with distance-exact means, traced inner sash and grime, PVC refits (block_gen flag, gasket, lapped sash), kSkipBack bug; wood passed the look gate in round 3, PVC pending a close reference; raw albedo wood 0.40, PVC 0.555 (within 1.4 % from 2 to 30 m) · `docs/agent-reports/shading.md` Windows, landed by claude-2
- 2026-12-21 3:19 AM CT · codex · engine · WARP startup smoke and shared transparent shader, four hardware views byte-identical, transparent medians tied or faster, local CI smoke 49.888 s, hosted run pending · `engine/warp-smoke`, `docs/agent-reports/engine.md`
- 2026-12-21 2:35 PM CT · claude-2 · coordinator · agent board with four signs of life (never "stalled"); resume prints digests (about 80 KB of notes to 25 KB) and failed pull requests · this PR
- 2026-12-21 2:50 PM CT · claude-2 · coordinator · `gpu_lock.py cpu`: builds and tests wait for a timing, a timing waits for builds already running; two heavy jobs at a time, no stdin · this PR
- 2026-12-21 3:42 PM CT · claude-2 · coordinator · test suite runs three at a time (170 s to 70 s); `texqa.py` follows shader-picked scans; `geomtest` coplanar check, kerbs and walks no longer share planes (9.7 to 1.7 m2) · this PR
- 2026-12-21 3:27 PM CT · claude-2 · engine · 4x anti-aliasing (tone-weighted resolve, puddle tags as classes, premultiplied glass layer, glow handed to bloom), a 64-frame reference and its error tool, one-startup batch captures, steady GPU timing · `engine/anti-aliasing`, `docs/agent-reports/engine.md`
- 2026-12-21 7:08 PM CT · claude-1 · geometry, shading · roofs and walked floors (phase 2b): membrane, snow from causes, treads; rebased on 4x anti-aliasing; landed by claude-2 · `docs/agent-reports/geometry.md`
- 2026-12-21 7:25 PM CT · claude-2 · coordinator · `gpu_lock.py` waits for any packaged Unreal game (it knew four games by name and missed the owner's), says so in `status`, and does not count that wait as a stall
- 2026-12-21 7:32 PM CT · claude-2 · engine · the scene pass skips triangle runs outside the view or facing away; same pictures, 0.3 ms saved close up and indoors · `docs/agent-reports/engine.md`
- 2026-12-21 7:35 PM CT · claude-3 · shading, street · ground snow from its causes (drift, scour, melt over heating mains, trodden lines) baked over yards, paths, verges and drives; landed by claude-2 · `docs/agent-reports/shading.md`
- 2026-12-21 8:52 PM CT · claude-1 · shading, geometry, street · steel entrance doors, intercom, air conditioners, dishes and flower-box soil with their real finishes; lamp disc traced to the rain film; landed by claude-2 · `docs/agent-reports/shading.md`
- 2026-12-21 8:58 PM CT · claude-1 · specular · rain film mixed by its share of the coat, so damp surfaces no longer sparkle; landed by claude-2 · `docs/agent-reports/specular.md`
- 2026-12-21 9:10 PM CT · claude-2 · engine · depth-only draws read each position once from a compact list; six views byte-identical · `docs/agent-reports/engine.md`
- 2026-12-21 9:18 PM CT · claude-2 · scenery · trees: scanned bark without a seam, round trunks with furrow relief and root flare, smooth shoots, snow from the wind; `treetest` with eleven planted mistakes · `docs/agent-reports/scenery.md`
- 2026-12-21 9:30 PM CT · claude-2 · specular, geometry · washing, lines, pegs and rugs as real cloth; sun shadow shards on curved cloth traced and fixed; +29,952 triangles after a cut that does not show · `docs/agent-reports/specular.md`
- 2026-12-21 9:40 PM CT · claude-3, claude-2 · shading · wall panels: four crops with wandering seams, foot wear on every storey · `docs/agent-reports/shading.md`
- 2026-12-21 10:25 PM CT · claude-2 · specular, engine · scene shader 315 KB to 246 KB so hosted CI finishes: see-through shading in its own shader, light through cloth in one ShadeLit; size guard in `spectest` · `docs/agent-reports/specular.md`
- 2026-12-21 10:30 PM CT · claude-1 · geometry, shading, specular · balcony doors as paired leaves, window frames toward the room, dry undersides · `docs/agent-reports/shading.md`
- 2026-12-21 10:45 PM CT · claude-2 · docs · stopping point: agents stopped and saved, play build de6293b handed to the owner, open work in order · `HANDOFF.md`
- 2026-12-22 6:55 AM CT · claude-2 · tools · the GPU lock clears a marker whose program is confirmed gone; selftest covers a live writer, a drawing scene and a changed marker · `HANDOFF.md`
- 2026-12-22 6:40 AM CT · claude-1 · geometry, shading · stairwell windows as two plain brown sashes, 16 triangles fewer · `docs/agent-reports/shading.md`
- 2026-12-22 7:15 AM CT · claude-2 · tools · a pull request with only notes skips the hosted build; 15 selftest cases, anything unclear gets the full check · `docs/WORKFLOW.md`
- 2026-12-22 7:30 AM CT · claude-2 · specular · white specks: a lamp behind a face no longer lights its bumps; seven new spectest checks · `docs/agent-reports/specular.md`
- 2026-12-22 7:40 AM CT · claude-3 · shading, street, scenery · snow finish group A: trodden lines with boot prints that go round posts, snow on kerb tops, low ridges for heaps, mounds and ground steps under one sheet · `docs/agent-reports/shading.md`
- 2026-12-22 8:05 AM CT · claude-2 · docs · corrected the flecks note, closed the overview budget, state of the milestone · `HANDOFF.md`
- 2026-12-22 8:25 AM CT · claude-1, claude-3, claude-2, codex · geometry, street, shading, scenery · snow caps on sills, rails and canopies; snow on cars and flat tops; stair-tower joints and no lamp light inside panel joints; bins and tyre swans rebuilt and painted · `docs/agent-reports/{shading,street,geometry}.md`
- 2026-12-22 8:35 AM CT · claude-3, claude-2 (profile begun by codex) · scenery, bake · faster start: statue 1.07 s to 0.16 s, lamp bake 3.6 s to 2.6 s, byte-identical mesh and pictures · `docs/agent-reports/{scenery,bake}.md`
- 2026-12-22 8:45 AM CT · claude-2, claude-3 · street, shading · litter urn at the hero porch rebuilt as a casting; no black specks from edge-on snow glints · `docs/agent-reports/{street,shading}.md`
- 2026-12-22 10:40 AM CT · claude-3 · shading, street · street banks as one low ploughed ridge, corner heaps gone, clean flower beds · `docs/agent-reports/shading.md`
- 2026-12-22 10:40 AM CT · claude-1 · shading, bake · no mirrored sun in panes, no sooty smudges on indoor walls · `docs/agent-reports/shading.md`
- 2026-12-22 10:40 AM CT · claude-2 · street, engine · lawn follows the curved curbs; snow glints once per pixel (WARP compile 92 s, was over 300) · `docs/agent-reports/{street,engine}.md`
