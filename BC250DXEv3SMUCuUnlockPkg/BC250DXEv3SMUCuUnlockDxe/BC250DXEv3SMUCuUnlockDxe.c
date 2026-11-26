/** @file
  BC250DXEv3SMUCuUnlockDxe.c

  BC-250 DXEv3 GPU CU unlock.

  Stages a native Xtensa payload (CuPayload.h) into free SMU SRAM just above the
  SMU governor payload and:

    * patches the firmware GPU-startup branch at SMU 0x2C28C to jump into the
      payload footer, which programs the per-bank GC WGP masks at the correct
      point (deploy / restore); and
    * installs the payload service entry into a free SMU tick-handler slot so
      the driver can synchronously snapshot / restore the factory GC registers.

  Factory baseline learning mirrors BC250-DXEv3-SMU-Core-Unlock: a one-shot
  cold boot is requested the first time a non-factory profile is selected, and
  the clean registers are captured and persisted (with a CRC-32 fingerprint).

  The GC registers live in the SMU-local address space and are banked through
  GRBM_GFX_INDEX; the payload performs all of those accesses.

  Copyright (C) 2026 RescueMei
  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#include <BC250ColdBoot.h>
#include <MeiMeiDXEv3CuConfigVar.h>
#include <MeiMeiDXEv3CuUnlockProtocol.h>
#include <MeiMeiDXEv3SmuUnlockProtocol.h>
#include <Smu/MeiMeiDXEv3SmuMap.h>

#include "Bc250Smu.h"
#include "CuPayload.h"
#include "CuMeta.h"
#include <Protocol/MeiMeiDXEv3DriverInfo.h>

//
// Driver identity reported to the BC250-DXEv3-Driver-Info telemetry driver.
//
#define BC250_CU_UNLOCK_VERSION  MEIMEIDXEV3_MAKE_VERSION (1, 0, 0)

STATIC EFI_HANDLE  mDriverInfoHandle = NULL;

STATIC CONST MEIMEIDXEV3_DRIVER_INFO  mDriverInfo = {
  MEIMEIDXEV3_DRIVER_INFO_REVISION,
  sizeof (MEIMEIDXEV3_DRIVER_INFO),
  L"CU-Unlock",
  BC250_CU_UNLOCK_VERSION,
  { 0x6F1C9A24, 0x3D58, 0x4E7B, { 0xA2, 0xC1, 0x9F, 0x0D, 0x6B, 0x8E, 0x44, 0x17 } },
  MEIMEIDXEV3_CU_SCHEMA,
  1,
  (MEIMEIDXEV3_DRIVER_CAP_CONFIG | MEIMEIDXEV3_DRIVER_CAP_PAYLOAD)
};

//
// Shared MeiMeiDXEv3 configuration variable vendor GUID.
//
EFI_GUID  gMeiMeiDXEv3ConfigVarGuid = MEIMEIDXEV3_CONFIG_VAR_GUID;

STATIC EFI_GUID  gBc250ColdBootVendorGuid = BC250_COLD_BOOT_VENDOR_GUID;

STATIC CONST CHAR16  mColdBootRequestMessage[] =
  L"Performing one-time cold reboot to learn factory GPU configuration.";

//
// SMU command-block layout (must match payload/src/cu_layout.h and cu_state.h).
// Placement comes from the canonical shared SMU map.
//
#define CU_STATE_ADDR  MEIMEIDXEV3_SMU_CU_STATE_BASE
#define CU_STATE_OFF   0x000140U
#define CU_STATE_BASE  (CU_STATE_ADDR + CU_STATE_OFF)

//
// Firmware GPU-startup branch we patch, its original value and the continuation
// the footer returns to (BIOS 3.00 / SMU 88.6.0).
//
#define CU_HOOK_ADDR     0x0002C28CU
#define CU_HOOK_OLD      0x47D21D0CU
#define CU_HOOK_CONT     0x0002C291U

//
// Tick-handler array (0xC700, 0x28 slots) and the slot the service entry uses.
// The governor uses 0x1F; use 0x1E so both can coexist.
//
#define CU_TICK_ARRAY    0x0000C700U
#define CU_TICK_SLOT     0x1EU
#define CU_TICK_ADDR     (CU_TICK_ARRAY + 4U * CU_TICK_SLOT)
#define CU_TICK_SLOT_NOOP 0x0001B220U   // stock handler in a free tick slot (BIOS 3)

//
// Scratch + command block span at CU_STATE_ADDR (save[0x40] + stack[0x100] +
// cu_state_t at +0x140); verified zero before use.
//
#define CU_STATE_SPAN    0x000001B0U

#define CU_PAYLOAD_WORDS (sizeof (cu_payload) / sizeof (UINT32))
//
// The payload image must not run into the config/state block.
//
#define CU_PAYLOAD_END (CU_PAYLOAD_BASE + CU_PAYLOAD_WORDS * 4U)
#define CU_FOOTER_ENTRY  (CU_PAYLOAD_BASE + CU_FOOTER_ENTRY_OFFSET)
#define CU_SERVICE_ENTRY (CU_PAYLOAD_BASE + CU_SERVICE_ENTRY_OFFSET)

STATIC_ASSERT (
  CU_PAYLOAD_BASE == MEIMEIDXEV3_SMU_CU_PAYLOAD_BASE,
  "CU payload base must match the shared SMU map"
  );
STATIC_ASSERT (
  CU_STATE_ADDR == MEIMEIDXEV3_SMU_CU_STATE_BASE,
  "CU state base must match the shared SMU map"
  );
STATIC_ASSERT (
  CU_STATE_SPAN <= MEIMEIDXEV3_SMU_CU_STATE_MAX,
  "CU state block must fit its shared SMU map lane"
  );
STATIC_ASSERT (
  CU_PAYLOAD_END <= CU_STATE_ADDR,
  "CU payload image must not reach the CU state block"
  );

#define CU_DELAY_AFTER_SERVICE_US  20000U

//
// Command-block field offsets (see payload/src/cu_state.h).
//
#define CUS_MAGIC     0x00U
#define CUS_VERSION   0x04U
#define CUS_ENABLE    0x08U
#define CUS_MODE      0x0CU
#define CUS_MASKS     0x10U
#define CUS_CAPTURE   0x20U
#define CUS_CAPTURED  0x24U
#define CUS_RESTORE   0x28U
#define CUS_STATUS    0x2CU
#define CUS_CC        0x30U
#define CUS_SPI       0x40U
#define CUS_RLC       0x50U
#define CUS_USER      0x60U

STATIC MEIMEIDXEV3_CU_UNLOCK_PROTOCOL  mCuProtocol;
STATIC EFI_HANDLE                       mCuProtocolHandle = NULL;

//
// ---- NVRAM helpers -------------------------------------------------------
//

STATIC
EFI_STATUS
ReadConfig (
  OUT CU_CONFIG  *Config
  )
{
  EFI_STATUS  Status;
  UINTN       Size;
  UINT32      Attributes;

  ZeroMem (Config, sizeof (CU_CONFIG));
  Size = sizeof (CU_CONFIG);

  Status = gRT->GetVariable (MEIMEIDXEV3_CU_VAR_NAME, &gMeiMeiDXEv3ConfigVarGuid, &Attributes, &Size, Config);
  if (Status == EFI_NOT_FOUND) {
    Config->Version = MEIMEIDXEV3_CU_SCHEMA;
    Config->Mode    = CU_UNLOCK_FACTORY;
    return EFI_SUCCESS;
  }
  if (EFI_ERROR (Status) || Size != sizeof (CU_CONFIG) || Config->Version != MEIMEIDXEV3_CU_SCHEMA ||
      Config->Mode > CU_UNLOCK_CUSTOM || Attributes != MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES) {
    if (Status == EFI_SUCCESS && Attributes != MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES) {
      DEBUG ((DEBUG_WARN,
              "Bc250CuUnlock: %s has attributes 0x%x (want 0x%x), using factory profile\n",
              MEIMEIDXEV3_CU_VAR_NAME, Attributes, MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES));
    }
    ZeroMem (Config, sizeof (CU_CONFIG));
    Config->Version = MEIMEIDXEV3_CU_SCHEMA;
    Config->Mode    = CU_UNLOCK_FACTORY;
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
WriteConfig (
  IN CONST CU_CONFIG  *Config
  )
{
  return gRT->SetVariable (MEIMEIDXEV3_CU_VAR_NAME, &gMeiMeiDXEv3ConfigVarGuid,
                           MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES, sizeof (CU_CONFIG), (VOID *)Config);
}

STATIC
EFI_STATUS
ReadSingleByteVar (
  IN  CHAR16   *Name,
  OUT UINT8    *Value,
  OUT BOOLEAN  *Found
  )
{
  EFI_STATUS  Status;
  UINTN       Size;

  *Value = 0;
  *Found = FALSE;
  Size   = sizeof (UINT8);

  Status = gRT->GetVariable (Name, &gMeiMeiDXEv3ConfigVarGuid, NULL, &Size, Value);
  if (Status == EFI_NOT_FOUND) {
    return EFI_SUCCESS;
  }
  if (EFI_ERROR (Status)) {
    return Status;
  }
  *Found = TRUE;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
WriteSingleByteVar (
  IN CHAR16  *Name,
  IN UINT8   Value
  )
{
  return gRT->SetVariable (Name, &gMeiMeiDXEv3ConfigVarGuid,
                           MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES, sizeof (UINT8), &Value);
}

STATIC
UINT32
BaselineCrc (
  IN CU_BASELINE  *Baseline
  )
{
  UINT32      Previous;
  UINT32      Crc;
  EFI_STATUS  Status;

  Previous = Baseline->Crc;
  Baseline->Crc = 0;
  Status = gBS->CalculateCrc32 (Baseline, sizeof (*Baseline), &Crc);
  Baseline->Crc = Previous;
  return EFI_ERROR (Status) ? 0 : Crc;
}

STATIC
BOOLEAN
BaselineValid (
  IN CU_BASELINE  *Baseline
  )
{
  UINTN  Index;

  if (Baseline->Magic != MEIMEIDXEV3_CU_BASELINE_MAGIC ||
      Baseline->Version != MEIMEIDXEV3_CU_BASELINE_VERSION ||
      Baseline->Reserved != 0 ||
      Baseline->Crc == 0 || Baseline->Crc != BaselineCrc (Baseline)) {
    return FALSE;
  }
  for (Index = 0; Index < 4; Index++) {
    if ((~((Baseline->Cc[Index] | Baseline->User[Index]) >> 16) & 0x1FU) == 0) {
      return FALSE;
    }
  }
  return TRUE;
}

STATIC
INTN
LoadBaseline (
  OUT CU_BASELINE  *Baseline
  )
{
  EFI_STATUS  Status;
  UINTN       Size;
  UINT32      Attr;

  ZeroMem (Baseline, sizeof (*Baseline));
  Size = sizeof (*Baseline);
  Status = gRT->GetVariable (MEIMEIDXEV3_CU_BASELINE_VAR_NAME, &gMeiMeiDXEv3ConfigVarGuid,
                             &Attr, &Size, Baseline);
  if (Status == EFI_NOT_FOUND) {
    return 0;
  }
  if (EFI_ERROR (Status) || Size != sizeof (*Baseline) || Attr != MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES ||
      !BaselineValid (Baseline)) {
    return -1;
  }
  return 1;
}

STATIC
EFI_STATUS
SaveBaseline (
  IN CU_BASELINE  *Baseline
  )
{
  return gRT->SetVariable (MEIMEIDXEV3_CU_BASELINE_VAR_NAME, &gMeiMeiDXEv3ConfigVarGuid,
                           MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES, sizeof (*Baseline), (VOID *)Baseline);
}

//
// ---- SMU command block ---------------------------------------------------
//

STATIC
EFI_STATUS
WriteState (
  IN UINT32  Offset,
  IN UINT32  Value
  )
{
  return Bc250SmuWriteDwordVerified (CU_STATE_BASE + Offset, Value);
}

STATIC
EFI_STATUS
ReadState (
  IN  UINT32  Offset,
  OUT UINT32  *Value
  )
{
  return Bc250SmuReadDword (CU_STATE_BASE + Offset, Value);
}

//
// ---- Payload staging -----------------------------------------------------
//

STATIC
EFI_STATUS
VerifyRegionZero (
  IN UINT32  Base,
  IN UINT32  Words
  )
{
  EFI_STATUS  Status;
  UINT32      Index;
  UINT32      Value;

  for (Index = 0; Index < Words; Index++) {
    Status = Bc250SmuReadDword (Base + Index * 4U, &Value);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if (Value != 0) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: region 0x%05x not zero @ +%u: 0x%08x\n",
        Base, Index * 4U, Value));
      return EFI_ABORTED;
    }
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
InjectPayload (VOID)
{
  EFI_STATUS  Status;
  UINTN       Index;
  UINT32      Dword;

  for (Index = 0; Index < CU_PAYLOAD_WORDS; Index++) {
    CopyMem (&Dword, cu_payload + Index * 4, sizeof (Dword));
    Status = Bc250SmuWriteDwordVerified (CU_PAYLOAD_BASE + (UINT32)Index * 4U, Dword);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: payload write failed at word %u\n", (UINT32)Index));
      return Status;
    }
  }
  return EFI_SUCCESS;
}

STATIC
UINT32
ComputeJump (
  IN UINT32  Pc,
  IN UINT32  Dst
  )
{
  INTN    Delta;
  UINT32  Inst;

  Delta = (INTN)Dst - (INTN)Pc - 4;
  Inst  = 6U | (((UINT32)Delta & 0x3FFFFU) << 6);
  return (Inst & 0x00FFFFFFU) | 0x47000000U;
}

STATIC
EFI_STATUS
InstallHook (VOID)
{
  return Bc250SmuWriteDwordVerified (CU_HOOK_ADDR, ComputeJump (CU_HOOK_ADDR, CU_FOOTER_ENTRY));
}

STATIC
EFI_STATUS
InstallServiceTick (VOID)
{
  EFI_STATUS  Status;
  UINT32      Existing;

  Status = Bc250SmuReadDword (CU_TICK_ADDR, &Existing);
  if (!EFI_ERROR (Status)) {
    DEBUG ((DEBUG_INFO, "Bc250CuUnlock: tick slot 0x%02x currently 0x%08x\n",
      CU_TICK_SLOT, Existing));
    if (Existing != CU_TICK_SLOT_NOOP && Existing != 0) {
      DEBUG ((DEBUG_WARN,
        "Bc250CuUnlock: tick slot 0x%02x is not the expected no-op (0x%05x); replacing 0x%08x\n",
        CU_TICK_SLOT, CU_TICK_SLOT_NOOP, Existing));
    }
  }
  return Bc250SmuWriteDwordVerified (CU_TICK_ADDR, CU_SERVICE_ENTRY);
}

//
// ---- Baseline capture / apply --------------------------------------------
//

STATIC
VOID
MasksFromConfig (
  IN  CONST CU_CONFIG  *Config,
  OUT UINT32            Masks[4]
  )
{
  UINTN  Index;

  Masks[0] = Masks[1] = Masks[2] = Masks[3] = 0;
  for (Index = 0; Index < 20; Index++) {
    if (Config->Mode == CU_UNLOCK_ALL || Config->Wgp[Index] != 0) {
      Masks[Index / 5] |= (1U << (Index % 5));
    }
  }
}

//
// A custom profile is valid only with at least one WGP selected in every bank.
// Every WGP selector must be a boolean; anything else is treated as a
// malformed profile and falls back to factory.
//
STATIC
BOOLEAN
CustomConfigValid (
  IN CONST CU_CONFIG  *Config
  )
{
  UINTN  Bank;
  UINTN  Wgp;
  UINTN  Sum;

  for (Bank = 0; Bank < 4; Bank++) {
    Sum = 0;
    for (Wgp = 0; Wgp < 5; Wgp++) {
      if (Config->Wgp[Bank * 5 + Wgp] > 1) {
        return FALSE;
      }
      if (Config->Wgp[Bank * 5 + Wgp] != 0) {
        Sum++;
      }
    }
    if (Sum == 0) {
      return FALSE;
    }
  }
  return TRUE;
}

//
// A failed capture must be bounded like the cold-boot request path: bump the
// persisted attempt counter and, at the cap, clear the learn flag so a broken
// capture cannot retry forever.
//
STATIC
VOID
RecordLearnFailure (
  IN CONST CHAR8  *Reason
  )
{
  UINT8    RetryCount;
  BOOLEAN  HaveRetry;
  UINT8    Retry;

  RetryCount = 0;
  HaveRetry  = FALSE;
  ReadSingleByteVar (MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME, &RetryCount, &HaveRetry);
  Retry = (UINT8)((HaveRetry ? RetryCount : 0) + 1);
  WriteSingleByteVar (MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME, Retry);

  DEBUG ((DEBUG_WARN, "Bc250CuUnlock: factory learn %a (attempt %u/%u)\n",
          Reason, Retry, MEIMEIDXEV3_CU_MAX_LEARN_ATTEMPTS));
  if (Retry >= MEIMEIDXEV3_CU_MAX_LEARN_ATTEMPTS) {
    WriteSingleByteVar (MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME, 0);
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: giving up factory learning after %u attempts\n", Retry));
  }
}

//
// Capture the factory registers via the service entry, with a short settle.
//
STATIC
EFI_STATUS
CaptureBaseline (
  OUT CU_BASELINE  *Baseline
  )
{
  EFI_STATUS  Status;
  UINT32      Captured = 0;
  UINT32      Index;
  UINT32      Words[16];

  Status = WriteState (CUS_CAPTURE, 1);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (Index = 0; Index < 100U && Captured == 0; Index++) {
    gBS->Stall (CU_DELAY_AFTER_SERVICE_US);
    Status = ReadState (CUS_CAPTURED, &Captured);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }
  if (Captured == 0) {
    return EFI_TIMEOUT;
  }

  ZeroMem (Baseline, sizeof (*Baseline));
  for (Index = 0; Index < 4U; Index++) {
    Status = ReadState (CUS_CC + Index * 4U, &Words[Index]);        if (EFI_ERROR (Status)) return Status;
  }
  for (Index = 0; Index < 4U; Index++) {
    Status = ReadState (CUS_SPI + Index * 4U, &Baseline->Spi[Index]); if (EFI_ERROR (Status)) return Status;
    Status = ReadState (CUS_RLC + Index * 4U, &Baseline->Rlc[Index]); if (EFI_ERROR (Status)) return Status;
    Status = ReadState (CUS_USER + Index * 4U, &Baseline->User[Index]);if (EFI_ERROR (Status)) return Status;
    Baseline->Cc[Index] = Words[Index];
  }

  Baseline->Magic   = MEIMEIDXEV3_CU_BASELINE_MAGIC;
  Baseline->Version = MEIMEIDXEV3_CU_BASELINE_VERSION;
  Baseline->Reserved = 0;
  Baseline->Crc     = BaselineCrc (Baseline);
  return Baseline->Crc ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

//
// Push the persisted factory registers into the command block so a restore
// (factory mode) writes them back instead of the zeroed command block fields.
//
STATIC
EFI_STATUS
WriteBaselineRegisters (
  IN CONST CU_BASELINE  *Baseline
  )
{
  UINTN  Index;

  for (Index = 0; Index < 4U; Index++) {
    if (EFI_ERROR (WriteState (CUS_CC   + Index * 4U, Baseline->Cc[Index])))   return EFI_DEVICE_ERROR;
    if (EFI_ERROR (WriteState (CUS_SPI  + Index * 4U, Baseline->Spi[Index])))  return EFI_DEVICE_ERROR;
    if (EFI_ERROR (WriteState (CUS_RLC  + Index * 4U, Baseline->Rlc[Index])))  return EFI_DEVICE_ERROR;
    if (EFI_ERROR (WriteState (CUS_USER + Index * 4U, Baseline->User[Index]))) return EFI_DEVICE_ERROR;
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
RequestColdBoot (VOID)
{
  return gRT->SetVariable (BC250_COLD_BOOT_VARIABLE_NAME, &gBc250ColdBootVendorGuid,
                           EFI_VARIABLE_BOOTSERVICE_ACCESS, sizeof (mColdBootRequestMessage),
                           (VOID *)mColdBootRequestMessage);
}

//
// Request privileged SMU access from the SMU-unlock driver for factory
// learning. The unlock is normally gated by the shared SmuUnlock variable; a
// one-shot learn needs privileged access regardless. Non-fatal: if the
// protocol is unavailable or the unlock fails, the learn bails.
//
STATIC
VOID
RequestPrivilegedAccess (VOID)
{
  EFI_STATUS                       Status;
  MEIMEIDXEV3_SMU_UNLOCK_PROTOCOL  *Unlock = NULL;

  Status = gBS->LocateProtocol (&gMeiMeiDXEv3SmuUnlockProtocolGuid, NULL, (VOID **)&Unlock);
  if (EFI_ERROR (Status) || (Unlock == NULL) || (Unlock->Grant == NULL)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: SMU-unlock protocol unavailable: %r\n", Status));
    return;
  }

  Status = Unlock->Grant (Unlock);
  DEBUG ((DEBUG_INFO, "Bc250CuUnlock: requested SMU access for learning: %r\n", Status));
}

//
// ---- Protocol ------------------------------------------------------------
//

STATIC
EFI_STATUS
EFIAPI
MeiMeiDxEv3GetCuBaseline (
  IN  MEIMEIDXEV3_CU_UNLOCK_PROTOCOL  *This,
  OUT CU_BASELINE                     *Baseline
  )
{
  if (Baseline == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  return (LoadBaseline (Baseline) == 1) ? EFI_SUCCESS : EFI_NOT_FOUND;
}

/**
  Decode the learned factory per-bank WGP masks from the factory baseline.

  The payload stores each bank's inactive-WGP field in CC as
  CU_CC_FROM_MASK(mask); invert that to recover the 5-bit active mask.

  @param[in]  This   Protocol instance pointer.
  @param[out] Masks  Four per-bank WGP masks.

  @retval EFI_SUCCESS   The masks were decoded.
  @retval EFI_NOT_FOUND No valid factory baseline is available.
**/
STATIC
EFI_STATUS
EFIAPI
MeiMeiDxEv3GetCuFactoryMask (
  IN  MEIMEIDXEV3_CU_UNLOCK_PROTOCOL  *This,
  OUT UINT32                          *Masks
  )
{
  CU_BASELINE  Baseline;
  UINTN        Bank;

  if (Masks == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (LoadBaseline (&Baseline) != 1) {
    return EFI_NOT_FOUND;
  }
  for (Bank = 0; Bank < 4; Bank++) {
    Masks[Bank] = (((~Baseline.Cc[Bank]) & 0xFFFF0000U) >> 16) & 0x1FU;
  }
  return EFI_SUCCESS;
}

//
// ---- Entry ---------------------------------------------------------------
//

EFI_STATUS
EFIAPI
BC250DXEv3SMUCuUnlockEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS   Status;
  CU_CONFIG    Config;
  CU_BASELINE  Baseline;
  CU_BASELINE  VerifyBaseline;
  INTN         Have;
  UINT8        LearnFlag;
  UINT8        RetryCount;
  BOOLEAN      HaveLearnFlag;
  BOOLEAN      HaveRetry;
  BOOLEAN      InvalidCustom;
  UINT32       Masks[4];
  UINT32       Version = 0;
  UINT32       CacheFlag = 0;
  UINT32       CacheMask = 0;
  EFI_PHYSICAL_ADDRESS  DmaPage;

  DEBUG ((DEBUG_INFO, "Bc250CuUnlock: entry\n"));
  //
  // Publish this driver's identity record for the telemetry driver before any
  // early return.
  //
  if (mDriverInfoHandle == NULL) {
    Status = gBS->InstallProtocolInterface (
                    &mDriverInfoHandle,
                    &gMeiMeiDXEv3DriverInfoProtocolGuid,
                    EFI_NATIVE_INTERFACE,
                    (VOID *)&mDriverInfo
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: driver info install failed: %r\n", Status));
    }
  }


  if (mCuProtocolHandle == NULL) {
    mCuProtocol.GetBaseline     = MeiMeiDxEv3GetCuBaseline;
    mCuProtocol.GetFactoryMask  = MeiMeiDxEv3GetCuFactoryMask;
    Status = gBS->InstallProtocolInterface (&mCuProtocolHandle, &gMeiMeiDXEv3CuUnlockProtocolGuid,
                                            EFI_NATIVE_INTERFACE, &mCuProtocol);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: protocol install failed: %r\n", Status));
    }
  }

  ReadConfig (&Config);
  Have = LoadBaseline (&Baseline);
  ReadSingleByteVar (MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME, &LearnFlag, &HaveLearnFlag);

  //
  // Reject an invalid custom profile by persisting Factory immediately, so a
  // malformed selection can never reach the payload. On a board without a
  // learned baseline, still perform the one-shot factory learn below; the
  // forced path lets the captured factory registers be restored instead of
  // leaving the GPU untouched.
  //
  InvalidCustom = (Config.Mode == CU_UNLOCK_CUSTOM) && !CustomConfigValid (&Config);
  if (InvalidCustom) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: invalid custom profile; reverting to factory\n"));
    Config.Mode = CU_UNLOCK_FACTORY;
    ZeroMem (Config.Wgp, sizeof (Config.Wgp));
    WriteConfig (&Config);
  }

  //
  // A one-shot factory learn needs privileged SMU access even when the
  // SmuUnlock variable is disabled; ask the SMU-unlock driver to grant it.
  // Normal operation continues to depend on the variable.
  //
  if (Have != 1) {
    RequestPrivilegedAccess ();
  }

  if (!Bc250SmuSecureAccessEnabled ()) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: SMU secure access unavailable; enable SMU Unlock\n"));
    return EFI_SUCCESS;
  }
  if (!Bc250SmuInterfaceVersion (&Version) || Version != BC250_SMU_IF_VERSION) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: SMU interface version 0x%x != 0x%x; skipping\n",
      Version, BC250_SMU_IF_VERSION));
    return EFI_SUCCESS;
  }

  DmaPage = 0xFFFFFFFFU;   /* AllocateMaxAddress: keep below 4 GiB */
  Status = gBS->AllocatePages (AllocateMaxAddress, EfiReservedMemoryType, 1, &DmaPage);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: DMA page allocation failed: %r\n", Status));
    return EFI_SUCCESS;
  }
  Bc250SmuSetDma ((VOID *)(UINTN)DmaPage);

  Status = Bc250SmuReadCacheState (&CacheFlag, &CacheMask);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: cannot read cache state: %r\n", Status));
    return EFI_SUCCESS;
  }

  //
  // Stage the payload into the verified-zero region just above the governor.
  //
  if (CU_PAYLOAD_END > CU_STATE_ADDR) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: CU payload overlaps config/state (0x%x > 0x%x)\n",
      CU_PAYLOAD_END, CU_STATE_ADDR));
    return EFI_BAD_BUFFER_SIZE;
  }
  Status = VerifyRegionZero (CU_PAYLOAD_BASE, CU_PAYLOAD_WORDS);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: payload region not free: %r\n", Status));
    return EFI_SUCCESS;
  }
  Status = VerifyRegionZero (CU_STATE_ADDR, CU_STATE_SPAN / 4U);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: state region not free: %r\n", Status));
    return EFI_SUCCESS;
  }
  Status = InjectPayload ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: payload injection failed: %r\n", Status));
    return EFI_SUCCESS;
  }
  Bc250SmuCachePublish (CU_PAYLOAD_BASE, CU_PAYLOAD_BASE + (UINT32)CU_PAYLOAD_WORDS * 4U, CacheFlag, CacheMask);

  //
  // Install the service tick so capture/restore can run synchronously.
  //
  Status = InstallServiceTick ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: service hook failed: %r\n", Status));
    return EFI_SUCCESS;
  }

  //
  // One-shot cold-boot factory learning (non-factory mode, or an invalid
  // custom request that needs the factory default, with no baseline yet).
  //
  if (Have != 1) {
    if (!HaveLearnFlag || LearnFlag == 0) {
      //
      // Bounded retries: stop requesting cold boots once the persisted attempt
      // counter is exhausted, so no state can loop reboots forever.
      //
      ReadSingleByteVar (MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME, &RetryCount, &HaveRetry);
      if (HaveRetry && RetryCount >= MEIMEIDXEV3_CU_MAX_LEARN_ATTEMPTS) {
        DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: giving up factory learning after %u attempts\n", RetryCount));
        return EFI_SUCCESS;
      }

      //
      // Disable the configured profile while the capture is pending so the
      // capture boot leaves the stock CU registers in place. The WGP selection
      // is preserved for when the user re-enables the driver.
      //
      Config.Mode = CU_UNLOCK_FACTORY;
      Status = WriteConfig (&Config);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: failed to persist factory state: %r\n", Status));
        return EFI_SUCCESS;
      }

      //
      // Persist the learn flag and confirm it stuck before requesting a reboot;
      // a silent NVRAM write failure must not cause a cold boot every boot.
      //
      Status = WriteSingleByteVar (MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME, 1);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: failed to set learn flag: %r\n", Status));
        return EFI_SUCCESS;
      }
      ReadSingleByteVar (MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME, &LearnFlag, &HaveLearnFlag);
      if (!HaveLearnFlag || LearnFlag == 0) {
        DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: learn flag did not persist; not requesting cold boot\n"));
        return EFI_SUCCESS;
      }

      WriteSingleByteVar (MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME, (UINT8)((HaveRetry ? RetryCount : 0) + 1));
      RequestColdBoot ();
      DEBUG ((DEBUG_INFO, "Bc250CuUnlock: cold boot requested to learn factory config\n"));
      return EFI_SUCCESS;
    }

    Status = CaptureBaseline (&Baseline);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "Bc250CuUnlock: baseline capture failed: %r\n", Status));
      RecordLearnFailure ("capture failed");
      return EFI_SUCCESS;
    }

    //
    // Do not persist (or clear the learn flag for) a captured baseline that
    // fails its own validation; otherwise the next boot would reject it and
    // re-request a cold boot indefinitely.
    //
    if (!BaselineValid (&Baseline)) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: captured baseline failed validation; not storing\n"));
      RecordLearnFailure ("validation failed");
      return EFI_SUCCESS;
    }

    Status = SaveBaseline (&Baseline);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: baseline store failed: %r\n", Status));
      RecordLearnFailure ("store failed");
      return EFI_SUCCESS;
    }

    //
    // Read the record back and re-validate before declaring success, then clear
    // the learn flag and the retry counter.
    //
    if (LoadBaseline (&VerifyBaseline) != 1) {
      DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: stored baseline did not verify\n"));
      RecordLearnFailure ("read-back failed");
      return EFI_SUCCESS;
    }

    WriteSingleByteVar (MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME, 0);
    WriteSingleByteVar (MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME, 0);
    Have = 1;
    DEBUG ((DEBUG_INFO, "Bc250CuUnlock: factory baseline captured and verified\n"));

    //
    // Leave the stock CU registers in place for the capture boot. The
    // configured profile is applied on the next boot once the driver is
    // enabled again.
    //
    DEBUG ((DEBUG_INFO, "Bc250CuUnlock: factory baseline captured; leaving stock CU registers for this boot\n"));
    return EFI_SUCCESS;
  }

  //
  // Configure the command block and stage the startup footer for apply/restore.
  //
  MasksFromConfig (&Config, Masks);

  Status = WriteState (CUS_MODE, Config.Mode);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: state write failed: %r\n", Status));
    return EFI_SUCCESS;
  }
  Status = WriteState (CUS_ENABLE, (Config.Mode == CU_UNLOCK_FACTORY) ? 0U : 1U);
  Status = WriteState (CUS_CAPTURE, 0U);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: state write failed: %r\n", Status));
    return EFI_SUCCESS;
  }

  //
  // Factory: load the persisted factory registers into the command block before
  // arming the restore, so the footer writes the captured values back rather
  // than the zeroed command-block fields.
  //
  if (Config.Mode == CU_UNLOCK_FACTORY) {
    Status = WriteBaselineRegisters (&Baseline);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "Bc250CuUnlock: baseline write failed: %r\n", Status));
      return EFI_SUCCESS;
    }
  }

  Status = WriteState (CUS_RESTORE, (Config.Mode == CU_UNLOCK_FACTORY) ? 1U : 0U);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: state write failed: %r\n", Status));
    return EFI_SUCCESS;
  }
  WriteState (CUS_MASKS + 0, Masks[0]);
  WriteState (CUS_MASKS + 4, Masks[1]);
  WriteState (CUS_MASKS + 8, Masks[2]);
  WriteState (CUS_MASKS + 12, Masks[3]);

  Status = InstallHook ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: footer hook failed: %r\n", Status));
    return EFI_SUCCESS;
  }
  Bc250SmuCachePublish (CU_HOOK_ADDR, CU_HOOK_ADDR + 4U, CacheFlag, CacheMask);

  DEBUG ((DEBUG_INFO, "Bc250CuUnlock: staged mode=%u (footer applies at next GPU init)\n", Config.Mode));
  return EFI_SUCCESS;
}
