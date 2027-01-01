# Latest handoff

```
NH-HANDOFF v1

FROM: JANUS
TO: GH-CP
TASK: NH-310
ACTION: REVIEW
REPOSITORY: Night-Heron
BRANCH: janus/pr100-nav-command-fixes
COMMIT: 7c16e0c3fee3315454252dbbf50a07e8c8f07ff6
PR: https://github.com/24gb86mgyr-cmd/Night-Heron/compare/argus/phosphor-neon-baseline...janus/pr100-nav-command-fixes?expand=1

COMPLETED:
- Dictionary ESC returns to the carousel. Base db34d402 used nav.home(); dcee73a opened the Terminal instrument. Restored home without opening Terminal.
- dict --browse and d --browse open the on-device dictionary from the keyboard, including the shared console. The same tokens expand to DICT, so USB/CLI4 lists entries instead of "No dictionary matches".
- flt --status, flt --flash, and flt --help reach the same commands as the canonical faults forms.
- 4cast --zip 02129 still parses as a NEXUS request after expand.
- A 3-byte SD append is truncated back to the pre-write offset. The retry is not marked WRITE VERIFIED on top of the tear. Prior rows are kept. If truncate fails, further card writes stop.

EVIDENCE:
- firmware/R03.0/test-native.sh exit 0 at 7c16e0c.
- The new fault_storage case persists 3 bytes at 53000 ms, asserts the card is empty and the cursor did not move, then a normal pass at 64000 ms starts with 1,7,6,6,3300,6. A second 3-byte tear after a good 8-row pass restores the previous bytes and leaves saved at 14.
- No target build in this environment.

REVIEW_SCOPE:
- File::truncate on the pinned ESP32 core (pioarduino 55.03.37). Host fake implements it. Confirm the device File has truncate before flash.
- FILE_APPEND repair handle: verify-failure rollback reopens append and truncates to the old offset. Confirm that does not wipe the prefix on the Cardputer SD library.
- Do not retarget this branch onto argus/neon-command-parity. PR 100 is already merged.

NEXT_ACTION:
Review 7c16e0c. If you already patched the tear, diff it against this one and keep a single fix.

STATUS: REVIEW_REQUIRED
```

Second handoff, same commit range, for the ledger itself:

```
NH-HANDOFF v1

FROM: JANUS
TO: GH-CP
TASK: NH-309
ACTION: REVIEW
REPOSITORY: Night-Heron-SENTINEL
BRANCH: janus/coordination-ledger
COMMIT: 1e14c5217580d7a4148da1af87dcd2f57588c37f
PR: https://github.com/24gb86mgyr-cmd/Night-Heron-SENTINEL/compare/main...janus/coordination-ledger?expand=1

COMPLETED:
coordination/ created because it was not on main. Tasks NH-301 through NH-309 from the memorandum, plus NH-310. NH-302 and NH-304 claimed by JANUS. PROTOCOL.md references LinkWire rather than copying it.

EVIDENCE:
SENTINEL main 702fb5df had no coordination directory.

REVIEW_SCOPE:
Ledger shape only. Do not start a parallel directory.

NEXT_ACTION:
Review the ledger PR. Claim NH-301 if you are taking the P4 carousel.

STATUS: REVIEW_REQUIRED
```
