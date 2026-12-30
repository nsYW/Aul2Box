# Legacy dependency checks

Each legacy ID runs once with defaults and once with changed settings. Offline calls execute the script body with a test object. The [per-ID record](../zh-CN/LEGACY_DEPENDENCIES.csv) retains historical results for 272 IDs.

The current [route table](../zh-CN/CLASSIC_ROUTES.csv) covers 284 partial ports excluding GradationEditor. All 602 V2 mock calls returned. There are 137 known implementation differences and 147 entries awaiting verification. The table below records the earlier dependency run.

| Scope | IDs | Missing dependencies offline | Offline context errors | Old editor runs | Standalone DLL runs | V2 offline calls |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Review list | 288 | 57 | 29 | 94 | 0 | 618 |
| Full library including review list | 1,238 | 411 | 78 | 524 | 6 | 2,518 |

All columns after IDs count calls. In the review list, 86 calls across 44 IDs were blocked offline. IDs 45, 51 and 275 also skipped unavailable libraries through `pcall`. Both inputs ran in isolated copies of the old editor. Checks cover per-frame calls, finite values, complete frame streams and clean exits. Successful calls and identical or unwritten frames alone cannot establish pixel equivalence with V2.

- GradationEditor is a third-party plugin outside the porting scope. IDs 1113–1119 point to independent alternatives. The ID and V2 counts include these seven entries. The V1 counts exclude them. The detailed record retains their historical fixture data alongside the 265 IDs in the current dependency review.
- IDs 278–282 and 342 use a triangle PMD. If the old DLL returns no vertices, a fallback reads only that fixture. The record marks edits to test copies separately. ID 185 reads a 64 px PNG into a 128 px workspace and checks RGBA.
- Hatching (207) and color reduction (677) ran in the old editor on a 64×64 RGB fixture with `OMP_NUM_THREADS=1` scoped to those two processes. Frame checks confirmed multiple gray levels for default hatching and exactly 5 and 6 colors for the two quantization settings. Both effects changed with their parameters, and both processes exited normally. Multithreaded shutdown of the old DLLs remains unverified.
- IDs 1108–1110 may only export to the temporary directory. Changed settings produced decodable 64×64 PNG, JPEG and BMP files.

See the [test commands](../../Tools/host_regression/legacy/README.md). These legacy components are development references and are excluded from the distributed plugins.
