#ifndef __MEIMEIDXEV3_CU_CONFIG_VAR_H__
#define __MEIMEIDXEV3_CU_CONFIG_VAR_H__

#include <Uefi.h>

#include <Uefi.h>
#include <Config/MeiMeiDXEv3Config.h>

#define MEIMEIDXEV3_CU_BASELINE_VAR_NAME   L"MeiMeiDXEv3CuFactoryBaselineVar"
#define MEIMEIDXEV3_CU_LEARN_FLAG_VAR_NAME L"MeiMeiDXEv3CuLearnFactoryFlag"
#define MEIMEIDXEV3_CU_LEARN_RETRY_VAR_NAME L"MeiMeiDXEv3CuLearnRetries"
#define MEIMEIDXEV3_CU_MAX_LEARN_ATTEMPTS  3U

//
// Factory baseline persisted by this driver in MeiMeiDXEv3CuFactoryBaselineVar.
// It captures the four banked GC registers (CC/SPI/RLC/USER) read on the clean
// cold boot. Crc is a CRC-32 fingerprint over the whole record with Crc zeroed,
// so later boots can validate it without touching the live GPU.
//
#define MEIMEIDXEV3_CU_BASELINE_MAGIC    0x31424347U
#define MEIMEIDXEV3_CU_BASELINE_VERSION  1U

typedef struct _CU_BASELINE {
  UINT32  Magic;
  UINT32  Version;
  UINT32  Crc;
  UINT32  Reserved;
  UINT32  Cc[4];
  UINT32  Spi[4];
  UINT32  Rlc[4];
  UINT32  User[4];
} CU_BASELINE;

#endif // __MEIMEIDXEV3_CU_CONFIG_VAR_H__
