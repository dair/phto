# Testing: AAE sidecar collision fix

**Plan Reference**: `docs/plan/0010.AAE.md`
**Status**: complete
**Coverage**: 8/8 acceptance criteria covered (100%)

Semantics chosen: **keep all**. Paired sidecar / relocated orphan is stored as
`<parentId>_<aaeId>.aae` in the parent's shard; an orphan before its parent stays `<aaeId>.aae`;
legacy rows with `storage_id == <parentId>` keep working without migration.

## Integrity invariant (core check)

`AaeSidecarIntegrityTest::integrityViolation()` is naming-independent: it hashes every file in every
root and requires (a) identical row sets in all target DBs, (b) exactly one file per row whose bytes
hash to the row id, in every root, (c) no unreferenced file, (d) `getImageData(id)` bytes hash to id.
`testIntegrityHelperDetectsStrayFile` proves the helper can fail.

## Test Inventory

| Test Name | File | Criteria Covered | Status |
|-----------|------|------------------|--------|
| testTwoDistinctAaesParentFirstKeepsIntegrity | imager/test/AaeSidecarIntegrityTest.cpp | two distinct AAEs, both kept, new naming in every root | ✅ |
| testThreeOrphansThenParentKeepsIntegrity | same | several orphans relocated to paired names | ✅ |
| testOrphanRelocationDoesNotCollide | same | orphan relocation + cascade leaves no files | ✅ |
| testAaeAddFileStreamedParentRelocation | same | streaming (>8 MB) parent relocation path | ✅ |
| testSameAaeTwiceIsDuplicateAndIntact | same | same AAE twice → DuplicateFile, same id, no extra file | ✅ |
| testDeleteOneOfTwoSidecarsLeavesOtherIntact | same | direct delete removes only own file, no leak | ✅ |
| testDeleteParentCascadesAndLeavesNoFiles | same | parent delete cascades all sidecars | ✅ |
| testDeleteAndReAddSidecar | same | delete then re-add same AAE | ✅ |
| testAmbiguousSidecarUnchangedAndLeavesNoStrayFile | same | AmbiguousSidecar unchanged, no stray file | ✅ |
| testOldLayoutSidecarReadable / Deletable / ParentDeleteCascades / SurvivesNewSecondAae | same | hand-built legacy `<pid>.aae` store: read, delete, cascade, coexist with new | ✅ |
| testTwoInstancesSameAaeConcurrently / DistinctAaesConcurrently | same | two Imagers on same targets (6 rounds each): safety only | ✅ |
| testIntegrityHelperDetectsStrayFile | same | helper self-check | ✅ |
| server_aae_sidecars_test (32 checks) | server/test/test_aae_sidecars.sh.in | PUT two AAEs → GET content own bytes; duplicate; delete one; cascade; orphans-then-parent; storage integrity (2 roots); port 19720 | ✅ |

Two existing tests asserting the old naming were updated by ae-dev (`testSidecarPathUsesParentHash`, `testSidecarStoredInBothRoots`).

## Verification

- Against the pre-fix product code (stashed, then restored): 12 imager_tests failures (10 new + the 2 old-naming ones) and 7 failing server checks. With the fix: imager_tests 140/140, server_aae_sidecars_test 32/32.
- Full suite 46/46 on clang twice and g++ once.

## Progress Log

- **2026-11-08**: Tests written, shown to fail on old code, green with the fix.

## Known Gaps

- Two writers on the same targets are an unsupported setup. Tests assert only safety there (rows keep matching files; unreferenced leftovers tolerated; each add may fail with a clean code). The cross-process ConstraintViolation branch is only exercised by chance.
- Fault-injected storage failure mid-relocation is not tested.
