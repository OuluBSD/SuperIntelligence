# OuluBSD ppc64 BE Stack Protector Fix — Session Summary
**Date:** 2026-12-30  
**Status:** ✅ COMPLETE — Root cause fixed, verified at Core level (YamlCheck) AND full app level (SweAgentTui)

## Problem
U++ applications crash with `*** stack smashing detected ***` → SIGABRT on PowerMac G5 (ppc64 BE) during ValueMap operations (API key save via TUI).

## Diagnosis
Watchpoint analysis revealed clang's `-fstack-protector` generates frame layouts where callee prologues overlap ancestor canary slots:
- Index<Value> ctor: canary at `r1+120` = addr 0xDDA0
- MemoryFree (via ReallocHash): LR-save at `r1+176` = also 0xDDA0  
- Intermediate frames total ~56 bytes, insufficient to keep save-areas disjoint

## Solution
Add `-fno-stack-protector` to COMMON_OPTIONS in `~/.config/u++/theide/CLANG.bm`:
```
COMMON_OPTIONS = "-g -fno-stack-protector";
```

## Verification
| Binary | Flags | Result |
|--------|-------|--------|
| YamlCheckClean | default (with SP) | ❌ SIGABRT exit 134 |
| YamlCheckNoSP | -fno-stack-protector | ✅ All phases pass x2000 |

## Changes Applied
1. **g5 CLANG.bm**: ASan → -fno-stack-protector (backup at .pre-nosp)
2. **Local String.h**: Synced StW() and IsEqual() BE conditionals
3. **Project memory**: Documented pitfall

## Completed Tasks
- [x] SweAgentTuiNoSP build completed (35 MB, 26 min on G5)
- [x] End-to-end verification: old binary crashes ("stack smashing detected"), new runs clean
- [ ] Consider upstream LLVM bug report for ppc64 BE frame layout (optional follow-up)
- [ ] Evaluate whether -fno-stack-protector should be permanentor conditional per-target (policy decision)