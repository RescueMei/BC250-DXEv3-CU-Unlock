#ifndef __MEIMEIDXEV3_CU_CONFIG_VAR_H__
#define __MEIMEIDXEV3_CU_CONFIG_VAR_H__

#include <Uefi.h>

//
// Vendor GUID shared by all MeiMeiDXEv3 configuration variables.
// 49CC168D-E8B0-4613-A807-16969986726F
//
extern EFI_GUID  gMeiMeiDXEv3ConfigVarGuid;

#define MEIMEIDXEV3_CONFIG_VAR_ATTRIBUTES \
  (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE)

//
// Config variable maintained by the BC250-DXEv3-Menu-Driver.
//
#define MEIMEIDXEV3_CU_VAR_NAME            L"MeiMeiDXEv3CuVar"

//
// Variables owned by this driver (factory-baseline learning).
//
#define MEIMEIDXEV3_CU_BASELINE_VAR_NAME   L"MeiMeiDXEv3CuFactoryBaselineVar"
#define MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME L"MeiMeiDXEv3CuLearnFactoryFlag"
#define MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME L"MeiMeiDXEv3CuLearnRetries"

//
// Maximum one-shot cold-boot learning attempts before giving up (a persisted
// counter, cleared once a capture is verified).
//
#define MEIMEIDXEV3_CU_MAX_LEARN_ATTEMPTS  3U

//
// CU_CONFIG layout (24 bytes), identical to the menu driver definition.
//   Version  must be MEIMEIDXEV3_CU_SCHEMA.
//   Mode     CU_UNLOCK_FACTORY / ALL / CUSTOM.
//   Reserved reserved for future use (must be zero).
//   Wgp[20]  per-WGP selection (each WGP supplies two CUs); index = bank*5 + wgp.
//
#define MEIMEIDXEV3_CU_SCHEMA  1

typedef struct {
  UINT8  Version;
  UINT8  Mode;
  UINT8  Reserved[2];
  UINT8  Wgp[20];
} CU_CONFIG;

//
// Factory baseline persisted by this driver in MeiMeiDXEv3CuFactoryBaselineVar.
// It captures the four banked GC registers (CC/SPI/RLC/USER) read on the clean
// cold boot. Crc is a CRC-32 fingerprint over the whole record with Crc zeroed,
// so later boots can validate it without touching the live GPU.
//
#define MEIMEIDXEV3_CU_BASELINE_MAGIC    0x31424347U
#define MEIMEIDXEV3_CU_BASELINE_VERSION  1U

typedef struct {
  UINT32  Magic;
  UINT32  Version;
  UINT32  Crc;
  UINT32  Reserved;
  UINT32  Cc[4];
  UINT32  Spi[4];
  UINT32  Rlc[4];
  UINT32  User[4];
} CU_BASELINE;

#define CU_UNLOCK_FACTORY  0
#define CU_UNLOCK_ALL      1
#define CU_UNLOCK_CUSTOM   2

#endif // __MEIMEIDXEV3_CU_CONFIG_VAR_H__
