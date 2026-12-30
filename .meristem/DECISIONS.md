<!-- meristem-template:v1 -->
# Decisions

Record decisions only when the choice or its rationale is likely to matter later.

Use entries like:

## YYYY-MM-DD — Decision

**Decision:**  
**Why:**  
**Alternatives considered:**  
**Constraints / consequences:**  
**Evidence / references:**  
**Supersedes:** none

## 2026-12-29 — Status authority

**Decision:** `README.md` and `docs/current-status.md` are the current implementation/status authority; dated evidence under `docs/` is retained for history.
**Why:** They already distinguish current implementation, installed artifacts, and historical experiments, and are more current than any scaffold summary.
**Alternatives considered:** Duplicating current status into `.meristem/PROJECT.md`; treating `docs/current-status.md` as only historical.
**Constraints / consequences:** Keep `PROJECT.md` as a durable pointer/summary with boundaries and uncertainties only; revise it when the status source changes or the cited revision cannot be reconciled.
**Evidence / references:** `README.md`; `docs/current-status.md` (cites source `5f3dd1e`, absent from this clone's history; current tree `ee1fd9f`).
**Supersedes:** none
