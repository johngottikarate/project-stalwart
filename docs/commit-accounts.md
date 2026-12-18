# Which account made which commit

The owner ran three AI accounts on one PC when these commits were made, by nickname: **claude-1**, **claude-2** and **codex** (**claude-3** joined on 2026-12-18) (docs/WORKFLOW.md, "Branches and pull requests"). From 2026-12-17 every AI commit names its account with an `Agent-Account:` trailer. This ledger covers the commits made before that rule.

Git history is **not** rewritten to add labels: that would change every commit ID on `main`, break the merged PR links and force every checkout to re-sync. This file is the record instead. Where the account can't be proven, it says "account unknown" rather than guess. "Work" and "commit" are listed apart where one account did the work and another landed it.

Built from `git log origin/main` on 2026-12-17 by claude-1 (coordinator). Only correct an entry with evidence, and say what the evidence is.

| Commit | Date | PR | Subject | Credit line says | Account | Note |
|---|---|---|---|---|---|---|
| `b70744a` | 2026-12-16 | direct | Stalwart: engine, director and shaders; geometry in progress | Claude | Claude, account unknown |  |
| `63bba95` | 2026-12-16 | direct | Initial commit | none | unknown (no credit trailer) |  |
| `ce25d6d` | 2026-12-16 | direct | Record the GitHub remote in the handoff | Claude | Claude, account unknown |  |
| `8167f3c` | 2026-12-16 | direct | Block geometry, AO bake and scene assembly; status update | Claude | Claude, account unknown |  |
| `29cf29f` | 2026-12-16 | direct | Tune dusk look; panels use cast-concrete scan; preview-only extra sources option | Claude | Claude, account unknown |  |
| `482a5ac` | 2026-12-16 | direct | Split scenery into ground, trees and props (shared site interface) | Claude | Claude, account unknown |  |
| `2bde14d` | 2026-12-16 | direct | Courtyard scenery: ground, bare trees and props; base scene integrated | Claude | Claude, account unknown |  |
| `ce8489d` | 2026-12-16 | direct | Fix window flicker and wavy glass | Claude | Claude, account unknown |  |
| `44476f7` | 2026-12-16 | direct | Set up square, statue, courtyard-life and facade-life tracks; references-first rule | Claude | Claude, account unknown |  |
| `7e8b2bc` | 2026-12-16 | direct | Add MAT_CLOTH and shader hooks for the statue and cloth tracks | Claude | Claude, account unknown |  |
| `9984dd9` | 2026-12-16 | direct | Record the completed NVIDIA study checkpoint | Codex | codex |  |
| `1a96707` | 2026-12-16 | direct | Recover and verify the Stalwart scene tracks | Claude + Codex | Claude + Codex, account unknown |  |
| `b650206` | 2026-12-16 | direct | Prioritize researched 3D interiors and practical street layouts after owner review | none | unknown (no credit trailer) |  |
| `919bbf6` | 2026-12-16 | direct | Add transparent pass, interior and street material contract, inspection views | Claude | Claude, account unknown |  |
| `c0d1c1e` | 2026-12-16 | direct | Add interior entry point, semantic layout records and street porch handoff | Claude | Claude, account unknown |  |
| `119682f` | 2026-12-16 | direct | Add a static shadow cube for the indoor lamp | Claude | Claude, account unknown |  |
| `dc9fce4` | 2026-12-16 | direct | Enforce the multi-agent workflow with CI and agent instructions | Claude | Claude, account unknown |  |
| `cd936a2` | 2026-12-16 | #1 | Record the main branch ruleset in the handoff | Claude | Claude, account unknown |  |
| `af1331a` | 2026-12-16 | #1 | Record the usage-limit stop and the checkpoint ref in the handoff | Claude | Claude, account unknown |  |
| `48ec0bb` | 2026-12-16 | #1 | Add an automatic hand-over for sessions that stop mid-task | Claude | Claude, account unknown |  |
| `3d209f9` | 2026-12-16 | #2 | Stop check_pr counting comments above a new INI section as a change to the one before | Claude | claude-1 |  |
| `bab041a` | 2026-12-16 | #2 | Record the QA report, the check_pr fix and the restart point in the handoff | Claude | claude-1 |  |
| `ebd4a96` | 2026-12-16 | #2 | Print hand-over notes as UTF-8 so non-ASCII text does not crash resume.py on Windows | Claude | claude-1 |  |
| `83b1f81` | 2026-12-16 | #2 | [qa] Layout and route validator, realism limits and review tools | Claude | claude-1 |  |
| `40554c3` | 2026-12-16 | #2 | [interior] Furnished 3D kitchen and living room behind the hero window | Claude | claude-1 |  |
| `76745d4` | 2026-12-16 | #2 | [street] Street to entrance_2 porch: drive, crossings, parking, bins, porch | Claude | claude-1 |  |
| `c0543fc` | 2026-12-16 | #2 | [coordinator] Integrate interior, street and QA; open entrance doorways | Claude | claude-1 |  |
| `3652ee5` | 2026-12-16 | #2 | [coordinator] Report the AO bake time on CI runners instead of failing | Claude | claude-1 |  |
| `f89fc7f` | 2026-12-16 | #3 | [interior] Finish the armchair and close the flat's mesh gaps | Claude + Codex | claude-1 (work), landed with codex | claude-1's agents rebuilt the armchair; the PR was assembled with Codex. |
| `2bcb08d` | 2026-12-16 | #3 | [qa] Detect unsupported parts and uncovered mesh edges | Claude + Codex | claude-1 (work), landed with codex | meshcheck was written by claude-1's agent. |
| `80ef091` | 2026-12-16 | #3 | [coordinator] Record armchair verification and update track rules | Claude + Codex | claude-1 + codex |  |
| `5de733f` | 2026-12-16 | #4 | [coordinator] Add tactile living-room materials and Cyrillic book spines | Codex | codex |  |
| `933335f` | 2026-12-16 | #5 | [coordinator] Add F11 borderless fullscreen | Codex | codex |  |
| `5684763` | 2026-12-16 | #5 | [coordinator] Set gothic lighting as the next scene milestone | Codex | codex |  |
| `bc9682f` | 2026-12-17 | #6 | [coordinator] Require evidence in the ingenuity answers and fill the missing sections | Claude | claude-1 (work), Claude session (commit) | The ingenuity culture and check were written by claude-1; the commit's account is unknown. |
| `69c48ef` | 2026-12-17 | #7 | [coordinator] Settle the gothic lighting contract: one light description, switched channel | Claude | codex (work), Claude session (commit) | The gothic lighting contract was designed by Codex while it coordinated the lighting pass; the commit's credit line names a Claude Code session, account unknown. |
| `48de91c` | 2026-12-17 | #7 | [coordinator] Hand-over tooling for parallel tracks: heartbeats, budgets, cited sources | Claude + Codex | claude-1 (work), claude-2 (commit) | Heartbeats, per-track task notes, budgets and CI check 7 were written by claude-1's coordinator; claude-2 landed them, together with Codex's contract notes. |
| `268c883` | 2026-12-17 | #8 | [qa] Gothic review cameras, dedicated-VRAM sampler and the integration verification | Claude | claude-1 (work), claude-2 (commit) | claude-1's QA agent verified the lighting pass; claude-2 landed it. |
| `e86daec` | 2026-12-17 | #9 | [geometry] Research backfill: cite real-world sources and record the measured gaps | Claude | claude-1 (work), claude-2 (commit) | claude-1's research agent; claude-2 landed it. |
| `dfc65db` | 2026-12-17 | #10 | [scenery] Research backfill: cite real-world sources and record the measured gaps | Claude | claude-1 (work), claude-2 (commit) | claude-1's research agent; claude-2 landed it. |
| `9b45b6f` | 2026-12-17 | #11 | [shading] Research backfill: cite real-world sources and record the measured gaps | Claude | claude-1 (work), claude-2 (commit) | claude-1's research agent; claude-2 landed it. |
| `615fdcb` | 2026-12-17 | #12 | [coordinator] One gamepad mapping behind a platform switch; PC only for now | Claude | claude-1 + claude-2 | claude-1 started the engine agent (input layer, platform switch); claude-2 finished it and decided PC only. |
