# BC250-DXEv3-CU-Unlock

Unlocks the BC-250 GPU compute units (up to 40 CU) by staging a small native
Xtensa payload into SMU SRAM and hooking the firmware GPU-startup path. The
profile is stored in `MeiMeiDXEv3CuVar` and edited from the menu under
**GPU Options -> GPU Compute Units**.

> **Firmware warning:** a bad SMU write or hook can leave the GPU/SMU
> unresponsive and require a cold power cycle. Test with a recovery path.

## At a glance

| Item | Value |
| --- | --- |
| Package / module | `BC250DXEv3SMUCuUnlockPkg` -> `MeiMeiDXEv3_SMU_CU_Unlock.efi` |
| Depex | `gEfiVariableArchProtocolGuid AND gMeiMeiDXEv3SmuUnlockProtocolGuid` |
| Produces | `gMeiMeiDXEv3CuUnlockProtocolGuid` (`GetBaseline`, `GetFactoryMask`) |
| Consumes | SMU-unlock protocol, cold-boot request variable, `MeiMeiDXEv3CuVar` |
| Configuration | `MeiMeiDXEv3CuVar`, 24 bytes |
| SMU SRAM | payload `0x3C000` (`0x400`), state `0x3C400` (`0x200`) |
| Compliance | [COMPLIANCE.md](COMPLIANCE.md) |

## Dependencies

`BC250-DXEv3-SMU-Unlock` must have opened the Q3 cluster; the Depex enforces it.
The one-shot learning path asks that driver for privileged access through
`Grant()`. Cold boots are requested through the `BC250-DXEv3-Cold-Boot` variable
contract.

## How it works

The GPU GC configuration is four banked registers
(`CC_GC_SHADER_ARRAY_CONFIG`, `GC_USER_SHADER_ARRAY_CONFIG`,
`SPI_PG_ENABLE_STATIC_WGP_MASK`, `RLC_PG_ALWAYS_ON_WGP_MASK`) selected through
`GRBM_GFX_INDEX`. Firmware rewrites them during AGESA/GPU init, so the driver
hooks that path instead of writing the registers directly:

```
 UEFI boot
   ├─ SMU Unlock            -> opens the SMU gated Q3 secure cluster
   └─ MeiMeiDXEv3_SMU_CU_Unlock (this driver)
        ├─ injects cu.bin (native Xtensa) into the CU lane
        ├─ installs cu_service_entry on free tick slot 0x1E
        └─ patches the GPU-startup branch at 0x2C28C to cu_footer_entry
                                     │
  GPU init (next reset) ────────────┘
   └─ cu_footer() programs the per-bank WGP masks from the command block
```

- **Apply**: `CC = 0xFFFF0000 & ~(mask << 16)`, `SPI = mask`, `RLC = mask` per
  bank.
- **Factory**: the captured CC/SPI/RLC/USER values are written back.
- **Learning**: the first time a non-factory profile is selected, the driver
  requests a one-shot cold boot; on the clean boot the service entry snapshots
  the 16 GC registers and persists them with a CRC-32 fingerprint in
  `MeiMeiDXEv3CuFactoryBaselineVar`.

A custom profile must keep at least one WGP enabled in every bank. An invalid
custom profile is rejected and replaced by the factory profile before it can
reach the payload.

## Configuration

Shared `CU_CONFIG` record:

- Header: `BC250-DXEv3-Shared/MeiMeiDXEv3SharedPkg/Include/Config/MeiMeiDXEv3Config.h`
- Variable: `MEIMEIDXEV3_CU_VAR_NAME` (`MeiMeiDXEv3CuVar`)
- Fields: `Version` (1), `Mode` (0 factory, 1 all, 2 custom), `Wgp[20]`

Missing, malformed, wrong-schema, or wrong-attribute configuration selects the
factory profile. The driver still stages its payload so it can restore factory
masks and learn them; it never applies a custom profile without a valid record.

Driver-owned persisted records (same vendor GUID and attributes):

| Variable | Purpose |
| --- | --- |
| `MeiMeiDXEv3CuFactoryBaselineVar` | Captured banked GC registers plus CRC-32. |
| `MeiMeiDXEv3CuLearnFlag` | One-shot learning marker. |
| `MeiMeiDXEv3CuLearnRetries` | Bounded retry counter for failed learning. |

## Protocols

Also publishes `gMeiMeiDXEv3DriverInfoProtocolGuid` with its name, version, module GUID, config schema, and payload version for the `BC250-DXEv3-Driver-Info` telemetry driver.

`gMeiMeiDXEv3CuUnlockProtocolGuid`
(`3B6F9C24-7D51-4A8E-B2C3-1F0D6E8A4417`), header
`<MeiMeiDXEv3CuUnlockProtocol.h>`.

- `GetBaseline()` returns the CRC-validated factory baseline record.
- `GetFactoryMask()` decodes the four per-bank WGP masks from that record.

Both return `EFI_NOT_FOUND` until learning has persisted a record. The baseline
parameter is an opaque `struct _CU_BASELINE *` so consumer copies of the header
stay self-contained. The protocol is installed before any early return.

## Native Xtensa payload

`payload/gen_payload.sh` builds `cu.bin` in the `bc250-xtensa` container and
emits `CuPayload.h` / `CuMeta.h`. The build's pre-build hook runs it before the
edk2 container starts; the generated headers are not committed. Standalone:

```bash
podman build -t localhost/bc250-xtensa:latest tools/xtensa
payload/gen_payload.sh
```

`payload/src/entry.S` provides `cu_footer_entry` (startup footer, returns to
`0x2C291`) and `cu_service_entry` (tick service, capture/restore).

## SMU SRAM placement

Payload at `0x3C000` (`0x400` bytes), save/stack/state at `0x3C400` (`0x200`);
the command block sits at `0x3C400 + 0x140 = 0x3C540`. `STATIC_ASSERT`s pin the
base addresses, the state span, and the payload/state separation. The payload
is verified all-zero before injection. See
[SMU_MEMORY_MAP.md](https://github.com/RescueMei/BC250-DXEv3-Shared/blob/main/docs/SMU_MEMORY_MAP.md).

## Verification

Payload, state, and hook writes use `Bc250SmuWriteDwordVerified`. The cache
publish flag and mask are saved, restored, and verified around every publish.
The firmware interface version is checked before any write.

## Build

```bash
./build_ffs.sh        # DXEBUILD wrapper: payload prebuild + edk2 container
```

Output:

- `Build/Output/MeiMeiDXEv3_SMU_CU_Unlock.efi`
- `Build/Output/MeiMeiDXEv3_SMU_CU_Unlock.ffs`

## Validation

2026-11-24, eight-driver stack, configured ceiling 2100 MHz: `DEPLOY_OK`,
40 CUs enumerated, actual clock 2100 MHz sustained, 82 C peak, 0 ring timeouts,
0 C2P timeouts, board reachable after 60 s Valley + 60 s Superposition. See
[COMPLIANCE.md](COMPLIANCE.md).

## Notes

- The GC register semantics and the `0x2C28C` footer hook are specific to BIOS
  3.00 / SMU 88.6.0.
- A new profile lands at the next GPU initialization; select the profile and
  reset.
