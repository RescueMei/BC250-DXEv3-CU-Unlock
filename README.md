# BC250-DXEv3-CU-Unlock

Unlocks the BC-250 GPU compute units (up to 40 CU) by staging a small native
Xtensa payload into the SMU and hooking the firmware GPU-startup path. The
configurable profile is stored in `MeiMeiDXEv3CuVar` and edited from the
shared menu driver under **GPU Options -> GPU Compute Units**.

> Firmware-level work. A bad SMU write can leave the GPU/SMU unresponsive and
> require a cold power cycle. Test with a verbose build and a recovery path.

## How it works

The GPU GC configuration is four banked registers (`CC_GC_SHADER_ARRAY_CONFIG`,
`GC_USER_SHADER_ARRAY_CONFIG`, `SPI_PG_ENABLE_STATIC_WGP_MASK`,
`RLC_PG_ALWAYS_ON_WGP_MASK`) selected through `GRBM_GFX_INDEX`, and the firmware
(re)writes them during AGESA/GPU init. This driver therefore does not write them
directly:

```
 UEFI boot
   ├─ SMU Unlock            → opens the SMU gated Q3 secure cluster
   └─ MeiMeiDXEv3_SMU_CU_Unlock (this driver)
        ├─ injects cu.bin (native Xtensa) into free SMU SRAM above the governor
        ├─ installs cu_service_entry on a free tick slot (synchronous capture)
        └─ patches the GPU-startup branch at 0x2C28C to cu_footer_entry
                                     │
  GPU init (next reset) ─────────────┘
   └─ cu_footer() programs the per-bank WGP masks from the command block
```

* **Prime/apply**: the footer reads the command block and applies
  `CC = 0xFFFF0000 & ~(mask<<16)`, `SPI = mask`, `RLC = mask` per bank.
* **Factory**: the footer writes the captured CC/SPI/RLC/USER values back.
* **Learning**: the first time a non-factory profile is selected, a one-shot
  cold boot is requested; on the clean boot the service entry snapshots the 16
  GC registers, which are persisted (`MeiMeiDXEv3CuFactoryBaselineVar`, with a
  CRC-32 fingerprint) and exposed through `gMeiMeiDXEv3CuUnlockProtocolGuid`.

## Native Xtensa payload

The SMU operations are native Xtensa C (`payload/src/cu.c`). The driver is
built with the standard shared mechanism; the pre-build hook regenerates the
payload on the host before the edk2 container starts:

```bash
./build_ffs.sh      # DXEBUILD build_ffs.sh wrapper (edk2 container)
```

`build.conf`'s `PREBUILD_CMD="bash payload/gen_payload.sh"` builds `cu.bin` in
the `bc250-xtensa` container and emits `CuPayload.h` / `CuMeta.h` (base + entry
offsets) into the driver package. These headers are generated, not committed;
the script also runs standalone after a one-time toolchain build:

```bash
podman build -t localhost/bc250-xtensa:latest tools/xtensa
payload/gen_payload.sh
```

`payload/src/entry.S` provides `cu_footer_entry` (startup footer; run at GPU
init, returns to 0x2C291) and `cu_service_entry` (tick service; capture/restore).

## Configuration (`MeiMeiDXEv3CuVar`, 24 bytes, GUID `49CC168D-…`)

| Offset | Field | Meaning |
| --- | --- | --- |
| 0 | `Version` | `1` |
| 1 | `Mode` | `0` Factory, `1` Unlock All, `2` Custom |
| 2 | `Reserved[2]` | zero |
| 4 | `Wgp[20]` | Custom selection (1 = active); index = bank*5 + wgp |

A custom profile must keep at least one WGP enabled in every bank.

## Layout

```
build_ffs.sh             thin wrapper over the DXEBUILD shared build script
build.conf               per-project config for build_ffs.sh
DXEBUILD/                shared build script (git submodule)
tools/xtensa/            Xtensa toolchain container (shared with the governor)
payload/                 native Xtensa CU payload
  src/cu.c               capture/apply/restore over the banked GC registers
  src/entry.S            footer + service entries
  src/cu_map.h           GC register addresses
  src/cu_layout.h        SMU-SRAM scratch/state layout
  src/cu_state.h         shared command block
BC250DXEv3SMUCuUnlockPkg/
  BC250DXEv3SMUCuUnlockDxe/   injecting DXE driver (edk2)
```

## SMU SRAM placement

The payload is linked at `0x3C200` (above the governor payload `0x3AE00` and
its state block `0x3C000`), the scratch/state block at `0x3C4C0` and the command
block at `0x3C600`; the driver verifies the target region is all-zero before
injecting. The absolute addresses must not collide with other SMU-SRAM owners
(note: the SMU firmware occupies `0x3E000` and above).

## Notes / status

- The GC register semantics and the 0x2C28C footer hook are firmware-specific
  (BIOS 3.00 / SMU 88.6.0). The hook's cache publish uses the SMU cache helper
  (`0x30B3`/`0x30EB`); the firmware interface version is verified (Q2 0x03).
- Applying a new profile lands at the next GPU initialization; select the
  profile and reset.
