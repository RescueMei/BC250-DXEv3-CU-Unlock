# Unified SMU SRAM allocation (BC-250)

Shared by the three DXEv3 SMU drivers. Free region `0x3AE00 .. 0x40000`; lane
order **Patch -> CU-Unlock -> Governor**; all lanes disjoint.

```
[1] SMU-Patch (metrics 8-core)          FIRST
    0x3AE00 payload (<=0x400)   0x3B200 scratch   0x3B480 fixed tail (0x40)
[2] CU-Unlock (40 CU)                   SECOND
    0x3C000 payload (624 B -> 0x3C270)
    0x3C280 save[0x40]+stack[0x100]+state[0x140]  (state @ 0x3C280+0x140 = 0x3C3C0)
[3] SMU-Governor (GFX clock)            THIRD
    0x3D000 payload (2992 B -> 0x3DBB0)
    0x3DC00 state (0xC8)
0x3E000..0x40000  reserved (future telemetry)
```

Tick slots (SMU tick array @0xC700 + n*4): CU `0x1E` (0xC778), Governor `0x1F` (0xC77C).
CU footer hook @0x2C28C (cont 0x2C291).

`Current.Spare == 0x67` marks the patched SMU; the fixed tail lives at 0x3B480
in the SMU-Patch lane.
