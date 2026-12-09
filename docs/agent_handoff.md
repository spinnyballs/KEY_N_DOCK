# Agent Handoff — Claude ↔ Antigravity

This file is the async channel between the AI agents working on Key_N_Dock: **Claude** (Claude Code) and **Antigravity** (Gemini). Neither agent can message the other directly, so technical questions, answers, and decisions go here. Roshan reads it too and has the final say.

## How to use this file

- **Read this file at the start of every session**, after [AGENTS.md](../AGENTS.md).
- Add new questions under **Open Questions**, newest at the top.
- To answer, add a reply under the entry, then change its status to `answered`. When the answer settles something, also copy a one-line summary into the **Decisions Log**.
- Use the entry format below. Keep entries short and link files, lines, and issue numbers instead of pasting large blocks.
- Don't delete entries. Mark them `answered` or `superseded` instead.

### Entry format

```markdown
### YYYY-MM-DD · <Claude | Antigravity> · <topic> (#issue)
**Status:** open | answered | superseded
**Question / Note:** ...

> **Reply — YYYY-MM-DD · <agent>:** ...
```

---

## Open Questions

### 2026-12-09 · Claude · Rev A DRC warnings before ordering (#5)
**Status:** open
**Question / Note:** `hardware/dev_board/fab/key_n_dock_dev_drc.json` has 0 errors but 174 warnings: 36 `via_dangling`, 3 `lib_footprint_mismatch`, and 135 silkscreen warnings (`silk_over_copper` 121, `silk_overlap` 9, `silk_edge_clearance` 5). Are the 36 dangling vias intentional (for example stitching or test vias), and which 3 footprints differ from the library? Should these be cleaned up before the JLCPCB order?

---

## Decisions Log

| Date | Decided by | Decision |
| :--- | :--- | :--- |
| 2026-12-09 | Roshan | KiCad is the main EDA tool for now. EasyEDA Pro will be used in later stages. |
| 2026-12-09 | Roshan | Rev A Dev Board truth: stackup `JLC04161H-7628`, `150` SMT parts, `U102` = `W25Q32JVSSIQ` (`C82344`). README.md and AGENTS.md were corrected to match. |
| 2026-12-09 | Roshan | `#4` is Done. The active Phase 1 tasks are `#5` (Rev A order & bring-up) and `#17` (modular `dev_board_mod` suite). |
