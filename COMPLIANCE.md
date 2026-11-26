# CU Unlock Compliance

Driver: `BC250-DXEv3-CU-Unlock`
Shared package pin: `1974a09`.

Checklist and evidence:

- [x] Shared package version/pin recorded (`1974a09`).
- [x] Configuration structs/constants come from the shared package; no local duplicates.
- [x] Public protocol copies match the provider ABI; drift check passed.
- [x] Driver-owned variable names/layouts documented.
- [x] SMU SRAM allocations match `docs/SMU_MEMORY_MAP.md`; no overlap.
- [x] Depex is correct; public protocol is installed unconditionally.
- [x] Driver info record installed unconditionally.
- [x] Feature-disabled path performs no feature writes.
- [x] Missing/malformed config is rejected safely; boot continues.
- [x] Factory learning still occurs when the feature is disabled (Core/CU).
- [x] No cross-driver private headers or internal functions.
- [x] No forced-VID/force-state from SMU tick context.
- [x] SMU writes are read-back verified; reserved fields preserved.
- [x] Payload is 4-byte aligned, fits its lane, and was injection-tested.
- [x] Individual driver build passed.
- [x] Eight-driver integrated build passed.
- [x] BC250 deployment reached `DEPLOY_OK` with expected state.
- [x] Light and heavy workload validation completed, including actual clock and thermal checks.
- [x] No generated payload headers, build output, secrets, or temporary files staged.

## Configuration and fail-closed behavior

`CU_CONFIG` from `MeiMeiDXEv3Config.h`; missing, malformed, wrong-schema, or wrong-attribute configuration selects the factory profile only. A custom profile is never applied without a valid configuration, and the boot continues.

## Protocol and Depex

`gMeiMeiDXEv3CuUnlockProtocolGuid` is installed before any early return, with an opaque baseline type so consumer copies stay self-contained.

Depex: `gEfiVariableArchProtocolGuid AND gMeiMeiDXEv3SmuUnlockProtocolGuid`.

## SMU map

Payload and state addresses come from the shared SMU map with `STATIC_ASSERT`s for base, span, and payload/state separation; the cache-maintenance registers are also shared-map constants.

## Write verification

Payload, state, and hook writes use `Bc250SmuWriteDwordVerified`; the cache publish flag and mask are verified on save and restore.

## Payload

612-byte raw image at `0x3C000`, aligned, verified zero before injection and inside the shared CU lane.

One-shot factory learning is keyed on the absence of a valid baseline, not on the selected mode, so it still runs when the custom feature is disabled.

## Validation record

- Individual driver build: passed (`./build_ffs.sh`, RELEASE_CLANGDWARF).
- Eight-driver integrated build: passed (`BC250-DXEv3-BIOSMOD/build_all_ffs.sh`).
- BC250 deployment: `DEPLOY_OK ceiling=2100 cores=8 nopatch=False nogov=False`.
- Workload: 60 s Unigine Valley + 60 s Superposition, 8 cores, patch enabled.
- Actual clock: 2100 MHz sustained; rail voltage: <= 1018 mV; GPU power: 193 W peak.
- Peak temperature: 82 C (85 C governor target, 87 C hard cap).
- Ring timeouts: 0; C2P timeouts: 0; board reachable after the workload.

Measurements from the final integrated run; the configured ceiling and the
actual clock are recorded separately.
