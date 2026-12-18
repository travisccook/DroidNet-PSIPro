# The PSI's command trace: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** a switch (`#PSL1`/`#PSL0`, `trace on|off`) that makes the ESP32 PSI answer each command with what it did,
plus a `#PSS` status query.

**Architecture:** the parser records an outcome in a global through a macro (empty on the Pro Micro); the mesh line path
counts it and, while the trace is on, answers the sender through psiReply(). The line queue keeps arrival times.

**Tech Stack:** C++ (Arduino, ESP32 and host mocks), test/host/run.sh.

**Spec:** docs/superpowers/specs/2026-12-18-psi-command-trace-design.md

## Global Constraints

- The Pro Micro images stay byte-identical: test/host/avr_baseline.sha256 (run.sh stage 9c).
- The trace is never saved; it is off after a restart and 30 minutes (1 800 000 ms) after it was turned on.
- Answers go only to the sender (a WCB's number, or 0 for the USB console), never broadcast. Text form `;S0#PS:...`.
- A command echoed in an ACK is cut at 40 characters.

## Review Focus

- A `#PS:ACK` coming back to a board (its own, or the other PSI's) must not be answered: it starts with `#PS:`, which
  psiNodeMeshLine() already swallows. Test: a `#PS:ACK 4T5 ran q=0` line from the mesh gets no answer.
- millis() wrapping between arrival and run: q is computed with unsigned subtraction. Test: arrival 0xFFFFFFF0, run at
  0x10 gives q=32.
- The 30-minute expiry with no traffic: checked when read, so `#PSL` after 30 min says off. Test with the mock clock.
- The trace on while a 32-section show arrives in one burst: one ACK per line, none lost silently (a refused send is
  counted in meshRepliesLost). Test: 34 lines, 34 ACKs.
- A command typed on the USB console with the trace on: the ACK is printed, q=0.

---

### Task 1: the line queue keeps each line's arrival time

**Files:** Modify `src/mesh/line_queue.h`, `src/mesh/mesh_lines.h` (meshPush), `src/esp32/mesh_glue.h` (none: it
calls meshPush). Test: `test/host/test_line_queue.cpp`.

**Interfaces:** Produces `bool push(uint8_t sender, const char* line, uint32_t stamp = 0)` and
`bool pop(char* out, uint8_t* sender, uint32_t* stamp = nullptr)`; `meshPush(sender, line)` stamps `millis()`.

- [ ] Test: push with stamps 5 and 9, pop returns them in order; pop with a null stamp still works.
- [ ] Implement; run stage 1k; commit.

### Task 2: outcome, counters, the trace, #PSL, #PSS, `trace` on the console

**Files:** `src/mesh/mesh_lines.h` (outcome enum `PsiOutcome {NONE, RAN, OTHER, HELD, BAD, CONTRACT}`,
`g_psiOutcome`, `struct PsiCounts {uint32_t rx, ran, other, held, bad, contract;}`, `psiTraceOn()`, the ACK in
`psiRunLine`'s callers), `src/main.cpp` (macro `PSI_OUTCOME(o)`: `g_psiOutcome = (o)` on PSI_MESH, empty otherwise;
called at the parser's refusals, in doTcommand, doDcommand, doPcommand), `src/mesh/psi_node.h` (#PSL, #PSS,
`trace` console words). Tests: `test/host/test_psi_node.cpp`, `test/host/test_mesh_lines.cpp`.

- [ ] Tests: `#PSL` → `;S0#PS:TRACE off`; `#PSL1` → `TRACE on 30 min`; then mesh `4T5` from 2 → one answer to 2,
  `;S0#PS:ACK 4T5 ran q=<n>`; `5T5` on the front → `other`; `4X` → `bad`; `0T1` → `ran`; a `!` line → `contract`;
  `#PSS` → `mode=1 ... rx=… ran=… other=1 bad=1 … trace=on`; `#PSL0` → off and no ACK after; 30 min on the mock clock →
  off; `trace on` on the console prints the ACK of a typed `4T5` with q=0; the Review Focus cases.
- [ ] Implement; run stages 1k, 1n and the whole run.sh (including 9c when PlatformIO is here); commit.

### Task 3: docs, image, both boards

- [ ] docs/ESP32_SETUP.md and docs/MESH_UPDATES.md (where #PSI is listed): the new commands. Commit.
- [ ] Build `PSIPro-qtpys3`; update both boards over the mesh from the Signal Booster; run the Comlink test again with
  the trace on; record the result in docs/BENCH_ESP32.md.
