# Swarm orchestration O3 telemetry report

Generated 2026-12-27T20:19:03 by o3-telemetry-report.py;
numbers aggregated verbatim from harness artifacts.

## Cost of the guard rails (unit level)

- Demo suite O1–O3: **119 checks**, all passing (tests 58, 60, 61, 62, 63, 64, 65, 66).
- Thread workers auto-approve their own tool calls unattended; contested writes die at the enforcement fence before any approval surfaces (Test 66, 8 checks).

## Observer dual-run: swarm-contention

- guarded leg: 4 passed; bypassed leg: 2 passed
- delta holds: **yes** (guard-path checks pass under enforcement only; the bypassed leg exhibits the violation it measures)

## Live slow-stack proof (real model over daemons + TUIs)

- status **completed**, wall 12828 ms, deliveries 2, refusals 0
- board_consults=579, board_deferrals=0, mails_delivered=1, nudges queued=0
- mailbox undeliverables after retry sweep: 4
- NOTE: worker mail replies were addressed to the orchestrator identity ('process-swarm') or raw session ids instead of transport worker names, so all 4 replies died after the retry sweep; routing guidance for workers is an open O4 flag
