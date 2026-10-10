/*
 * CU-unlock command block, shared by the SMU payload and the DXE driver.
 * Plain C types so both Xtensa and x86-64 can include it.
 */
#ifndef BC250_CU_STATE_H
#define BC250_CU_STATE_H

#define CU_MAGIC    0x42435543u /* "CUB" */
#define CU_VERSION  1u

#define CU_CMD_NONE     0u
#define CU_CMD_CAPTURE  1u
#define CU_CMD_APPLY    2u
#define CU_CMD_RESTORE  3u

typedef struct {
  unsigned magic;        /* CU_MAGIC once the payload has initialised */
  unsigned version;
  unsigned enable;       /* DXE: 1 = hold the selected profile */
  unsigned mode;         /* DXE: 1 = all, 2 = custom */
  unsigned masks[4];     /* DXE: per-bank active-WGP mask (5 bits) */
  unsigned capture;      /* DXE: 1 = snapshot factory registers at init */
  unsigned captured;     /* payload: 1 once the snapshot has been taken */
  unsigned restore;      /* DXE: 1 = write the captured registers back */
  unsigned status;       /* payload: last operation result */
  unsigned cc[4];
  unsigned spi[4];
  unsigned rlc[4];
  unsigned user[4];
} cu_state_t;

#endif /* BC250_CU_STATE_H */
