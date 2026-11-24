#include "Bc250Smu.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/PciSegmentLib.h>
#include <Library/TimerLib.h>

#define BC250_HOST_SEG  0
#define BC250_HOST_BUS  0
#define BC250_HOST_DEV  0
#define BC250_HOST_FUN  0

#define BC250_PCI_ADDR(Offset) \
  PCI_SEGMENT_LIB_ADDRESS (BC250_HOST_SEG, BC250_HOST_BUS, BC250_HOST_DEV, BC250_HOST_FUN, (Offset))

STATIC VOID  *mDma;
STATIC UINT8  mTransportAlive = 1;

VOID
Bc250SmuSetDma (
  IN VOID  *DmaPage
  )
{
  mDma = DmaPage;
}

UINT32
Bc250SmnRead32 (
  IN UINT32  Register
  )
{
  UINT32  Previous;
  UINT32  Value;

  Previous = PciSegmentRead32 (BC250_PCI_ADDR (BC250_SMN_INDEX_OFFSET));
  PciSegmentWrite32 (BC250_PCI_ADDR (BC250_SMN_INDEX_OFFSET), Register);
  Value = PciSegmentRead32 (BC250_PCI_ADDR (BC250_SMN_DATA_OFFSET));
  PciSegmentWrite32 (BC250_PCI_ADDR (BC250_SMN_INDEX_OFFSET), Previous);
  return Value;
}

VOID
Bc250SmnWrite32 (
  IN UINT32  Register,
  IN UINT32  Value
  )
{
  UINT32  Previous;

  Previous = PciSegmentRead32 (BC250_PCI_ADDR (BC250_SMN_INDEX_OFFSET));
  PciSegmentWrite32 (BC250_PCI_ADDR (BC250_SMN_INDEX_OFFSET), Register);
  PciSegmentWrite32 (BC250_PCI_ADDR (BC250_SMN_DATA_OFFSET), Value);
  PciSegmentWrite32 (BC250_PCI_ADDR (BC250_SMN_INDEX_OFFSET), Previous);
}

STATIC
BOOLEAN
IsDoneStatus (
  IN UINT32  Status
  )
{
  return (BOOLEAN)(Status == BC250_SMU_RETURN_OK              ||
                   Status == BC250_SMU_RETURN_FAILED          ||
                   Status == BC250_SMU_RETURN_UNKNOWN_CMD     ||
                   Status == BC250_SMU_RETURN_REJECTED_PREREQ ||
                   Status == BC250_SMU_RETURN_REJECTED_BUSY);
}

STATIC
EFI_STATUS
WaitForDoneStatus (
  IN  UINT32  RspAddress,
  OUT UINT32  *Status
  )
{
  UINT64  Start;
  UINT64  ElapsedUs;
  UINT32  Value;
  UINTN   Iterations;

  Start      = GetPerformanceCounter ();
  Iterations = 0;
  for (;;) {
    Value = Bc250SmnRead32 (RspAddress);
    if (IsDoneStatus (Value)) {
      *Status = Value;
      return EFI_SUCCESS;
    }
    ElapsedUs = DivU64x32 (GetTimeInNanoSecond (GetPerformanceCounter () - Start), 1000U);
    if (ElapsedUs >= BC250_TIMEOUT_US || ++Iterations >= BC250_POLL_MAX_ITER) {
      *Status = Value;
      mTransportAlive = 0;
      return EFI_TIMEOUT;
    }
    MicroSecondDelay (BC250_POLL_DELAY_US);
  }
}

/*
 * Send a command on Q2 (six arg words) or Q3 (one arg word), matching the
 * reference mailbox order. On success Args[] holds the response words and
 * *Status the terminal queue status.
 */
STATIC
BOOLEAN
SmuSend (
  IN  UINTN   Queue,
  IN  UINT32  Message,
  IN OUT UINT32 Args[6],
  OUT UINT32  *Status
  )
{
  UINT32  Cmd = (Queue == 2) ? BC250_Q2_CMD : BC250_Q3_CMD;
  UINT32  Rsp = (Queue == 2) ? BC250_Q2_RSP : BC250_Q3_RSP;
  UINT32  Arg = (Queue == 2) ? BC250_Q2_ARG : BC250_Q3_ARG;
  UINTN   Words = (Queue == 2) ? 6U : 1U;
  UINTN   Index;

  if (!mTransportAlive) {
    return FALSE;
  }
  if (EFI_ERROR (WaitForDoneStatus (Rsp, Status))) {
    return FALSE;
  }

  Bc250SmnWrite32 (Rsp, 0);
  for (Index = 0; Index < Words; Index++) {
    Bc250SmnWrite32 (Arg + (UINT32)(Index * sizeof (UINT32)), Args[Index]);
  }
  Bc250SmnWrite32 (Cmd, Message);

  if (EFI_ERROR (WaitForDoneStatus (Rsp, Status))) {
    return FALSE;
  }
  if (*Status != BC250_SMU_RETURN_OK) {
    return FALSE;
  }

  for (Index = 0; Index < Words; Index++) {
    Args[Index] = Bc250SmnRead32 (Arg + (UINT32)(Index * sizeof (UINT32)));
  }
  return TRUE;
}

BOOLEAN
Bc250SmuSecureAccessEnabled (
  VOID
  )
{
  UINT32  Args[6];
  UINT32  Rsp;

  ZeroMem (Args, sizeof (Args));
  //
  // SmuSend() only succeeds on STATUS_OK; anything else (rejected / unknown /
  // failed) means the privileged path is unavailable.
  //
  if (!SmuSend (3, BC250_Q3_MSG_SMN_PROBE, Args, &Rsp)) {
    DEBUG ((DEBUG_WARN, "Bc250CuUnlock: SMN probe failed (status 0x%02x)\n", Rsp));
    return FALSE;
  }
  return TRUE;
}

BOOLEAN
Bc250SmuInterfaceVersion (
  OUT UINT32  *Version
  )
{
  UINT32  Args[6];
  UINT32  Rsp;

  ZeroMem (Args, sizeof (Args));
  if (!SmuSend (2, 0x03U, Args, &Rsp)) {
    return FALSE;
  }
  *Version = Args[0];
  return TRUE;
}

EFI_STATUS
Bc250SmuCommand (
  IN  CONST UINT32  In[6],
  OUT UINT32        *Out
  )
{
  UINT32  Args[6];
  UINT32  Rsp;

  CopyMem (Args, In, sizeof (Args));
  if (!SmuSend (2, BC250_Q2_MSG_TRANSFER, Args, &Rsp)) {
    return EFI_DEVICE_ERROR;
  }
  if (Out != NULL) {
    *Out = Args[0];
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Bc250SmuMarker (
  IN CONST UINT32  In[6],
  IN UINT32        Expected
  )
{
  UINT32  Out = 0;

  if (EFI_ERROR (Bc250SmuCommand (In, &Out))) {
    return EFI_DEVICE_ERROR;
  }
  return (Out == Expected) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

EFI_STATUS
Bc250SmuReadDword (
  IN  UINT32  Address,
  OUT UINT32  *Value
  )
{
  UINT32  Args[6];
  UINT32  Rsp;
  UINT64  Phys;

  if (mDma == NULL) {
    return EFI_NOT_READY;
  }
  Phys = (UINT64)(UINTN)mDma;

  ZeroMem (Args, sizeof (Args));
  Args[0] = BC250_SUB_SRAM_LOAD;
  Args[2] = Address;
  Args[3] = 1;
  if (!SmuSend (2, BC250_Q2_MSG_TRANSFER, Args, &Rsp) || (Args[0] != 2 && Args[0] != 3)) {
    return EFI_DEVICE_ERROR;
  }

  *(volatile UINT32 *)mDma = 0xA53CC35A;
  WriteBackInvalidateDataCacheRange (mDma, sizeof (UINT32));

  ZeroMem (Args, sizeof (Args));
  Args[0] = BC250_SUB_SMU2DRAM;
  Args[1] = (UINT32)(Phys >> 32);
  Args[2] = (UINT32)(Phys & 0xFFFFFFFFU);
  Args[3] = 1;
  if (!SmuSend (2, BC250_Q2_MSG_TRANSFER, Args, &Rsp) || Args[0] != 3) {
    return EFI_DEVICE_ERROR;
  }

  WriteBackInvalidateDataCacheRange (mDma, sizeof (UINT32));
  *Value = *(volatile UINT32 *)mDma;
  return EFI_SUCCESS;
}

EFI_STATUS
Bc250SmuWriteDword (
  IN UINT32  Address,
  IN UINT32  Value
  )
{
  UINT32  Args[6];
  UINT32  Rsp;

  ZeroMem (Args, sizeof (Args));
  Args[0] = Address;
  if (!SmuSend (3, BC250_Q3_MSG_SET_WRITE_PTR, Args, &Rsp)) {
    return EFI_DEVICE_ERROR;
  }

  ZeroMem (Args, sizeof (Args));
  Args[0] = Value;
  if (!SmuSend (3, BC250_Q3_MSG_WRITE_THROUGH, Args, &Rsp)) {
    return EFI_DEVICE_ERROR;
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Bc250SmuWriteDwordVerified (
  IN UINT32  Address,
  IN UINT32  Value
  )
{
  EFI_STATUS  Status;
  UINT32      ReadBack;

  Status = Bc250SmuWriteDword (Address, Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = Bc250SmuReadDword (Address, &ReadBack);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  if (ReadBack != Value) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: verify failed @0x%05x want 0x%08x got 0x%08x\n",
      Address, Value, ReadBack));
    return EFI_DEVICE_ERROR;
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Bc250SmuReadCacheState (
  OUT UINT32  *Flag,
  OUT UINT32  *Mask
  )
{
  EFI_STATUS  Status;

  Status = Bc250SmuReadDword (BC250_CP_FLAG, Flag);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = Bc250SmuReadDword (BC250_CP_MASK, Mask);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
CacheHelper (
  IN UINT32  Function,
  IN UINT32  Address,
  IN UINT32  Flag,
  IN UINT32  Mask
  )
{
  UINT32      Args[6];
  UINT32      Out = 0;
  EFI_STATUS  Status;

  Status = Bc250SmuWriteDwordVerified (BC250_CP_FLAG, Flag);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = Bc250SmuWriteDword (BC250_CP_CB, Function);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem (Args, sizeof (Args));
  Args[0] = 0x3AU;
  Args[1] = 0x22U;
  Args[4] = Address;
  Status = Bc250SmuCommand (Args, &Out);
  if (EFI_ERROR (Status) || (Out != 2 && Out != 3)) {
    DEBUG ((DEBUG_ERROR, "Bc250CuUnlock: cache helper 0x%x @0x%05x out=0x%x\n", Function, Address, Out));
    return EFI_DEVICE_ERROR;
  }

  /* Restore scratch state after every callback. */
  Status = Bc250SmuWriteDwordVerified (BC250_CP_MASK, Mask);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  return Bc250SmuWriteDwordVerified (BC250_CP_FLAG, Flag);
}

EFI_STATUS
Bc250SmuCachePublish (
  IN UINT32  Start,
  IN UINT32  End,
  IN UINT32  Flag,
  IN UINT32  Mask
  )
{
  UINT32      Address;
  UINT32      Args[6];
  EFI_STATUS  Status;

  for (Address = Start & ~15U; Address < End; Address += 16U) {
    Status = CacheHelper (0x30B3U, Address, Flag, Mask);   /* data cache */
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }
  for (Address = Start & ~31U; Address < End; Address += 32U) {
    Status = CacheHelper (0x30EBU, Address, Flag, Mask);   /* instruction cache */
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  ZeroMem (Args, sizeof (Args));
  Args[0] = 0x0EU;
  return Bc250SmuMarker (Args, 3);
}
