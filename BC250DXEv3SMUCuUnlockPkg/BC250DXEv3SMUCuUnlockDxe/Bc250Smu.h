#ifndef __BC250_SMU_H__
#define __BC250_SMU_H__

#include <Uefi.h>
#include <Smu/MeiMeiDXEv3SmuMap.h>

//
// Host bridge SMN indirect access window (PCI config space).
//
#define BC250_SMN_INDEX_OFFSET  0xB8
#define BC250_SMN_DATA_OFFSET   0xBC

//
// SMU mailbox queues (SMN addresses).
//
#define BC250_Q2_CMD            0x03B10528U
#define BC250_Q2_RSP            0x03B10564U
#define BC250_Q2_ARG            0x03B10998U
#define BC250_Q3_CMD            0x03B10A20U
#define BC250_Q3_RSP            0x03B10A80U
#define BC250_Q3_ARG            0x03B10A88U

//
// Queue messages / sub-commands.
//
#define BC250_Q2_MSG_TRANSFER         0x0AU
#define BC250_SUB_SRAM_LOAD           0x1FU
#define BC250_SUB_SMU2DRAM            0x14U
#define BC250_Q3_MSG_SET_WRITE_PTR    0x28U
#define BC250_Q3_MSG_WRITE_THROUGH    0x29U
#define BC250_Q3_MSG_SMN_PROBE        0x2AU

#define BC250_SMU_RETURN_OK              0x01U
#define BC250_SMU_RETURN_FAILED          0xFFU
#define BC250_SMU_RETURN_UNKNOWN_CMD     0xFEU
#define BC250_SMU_RETURN_REJECTED_PREREQ 0xFDU
#define BC250_SMU_RETURN_REJECTED_BUSY   0xFCU

#define BC250_POLL_DELAY_US  2000U
#define BC250_TIMEOUT_US     5000000U
//
// Hard iteration cap so a null/absent TimerLib (constant GetPerformanceCounter)
// cannot make the time bound unreachable and hang DXE forever.
//
#define BC250_POLL_MAX_ITER  1000000U

//
// SMU cache-maintenance helper invocation (see the SMU firmware map). The
// helper calls a firmware routine at Cb() with Flag/Mask restored afterward.
//
#define BC250_CP_CB    MEIMEIDXEV3_SMU_CACHE_CB_ADDR
#define BC250_CP_FLAG  MEIMEIDXEV3_SMU_CACHE_FLAG_ADDR
#define BC250_CP_MASK  MEIMEIDXEV3_SMU_CACHE_MASK_ADDR

//
// SMU driver interface version expected by this firmware (Q2 message 0x03).
//
#define BC250_SMU_IF_VERSION  0x17U

UINT32  Bc250SmnRead32 (IN UINT32 Register);
VOID    Bc250SmnWrite32 (IN UINT32 Register, IN UINT32 Value);

//
// A single reserved below-4GiB DMA page is required for SMU->DRAM reads.
//
VOID Bc250SmuSetDma (IN VOID *DmaPage);

BOOLEAN Bc250SmuSecureAccessEnabled (VOID);
BOOLEAN Bc250SmuInterfaceVersion (OUT UINT32 *Version);

EFI_STATUS Bc250SmuReadDword (IN UINT32 Address, OUT UINT32 *Value);
EFI_STATUS Bc250SmuWriteDword (IN UINT32 Address, IN UINT32 Value);
EFI_STATUS Bc250SmuWriteDwordVerified (IN UINT32 Address, IN UINT32 Value);

EFI_STATUS Bc250SmuCommand (IN CONST UINT32 In[6], OUT UINT32 *Out);
EFI_STATUS Bc250SmuMarker (IN CONST UINT32 In[6], IN UINT32 Expected);

//
// Read the runtime cache state and publish (data + instruction cache) a range
// of SMU addresses so a freshly written code patch is actually fetched.
//
EFI_STATUS Bc250SmuReadCacheState (OUT UINT32 *Flag, OUT UINT32 *Mask);
EFI_STATUS Bc250SmuCachePublish (IN UINT32 Start, IN UINT32 End,
                                 IN UINT32 Flag, IN UINT32 Mask);

#endif // __BC250_SMU_H__
