/* The pass-through request as release 2026.12.19's libcicplay.so fills it in (its code at 0x17cf60): 52 bytes. */
#ifndef CIC_DCMD_CAM_H
#define CIC_DCMD_CAM_H
#include <stdint.h>
typedef struct {
    uint32_t cam_flags;       /* 0 */
    uint8_t unproven1[3];
    uint8_t cam_status;       /* 7 */
    uint8_t unproven2[12];
    uint8_t cam_sense_len;    /* 20 */
    uint8_t cam_cdb_len;      /* 21 */
    uint8_t unproven3[2];
    uint32_t cam_sense_ptr;   /* 24 */
    uint8_t unproven4[8];
    uint8_t cam_cdb[16];      /* 36 */
} CAM_PASS_THRU;
typedef char cam_pass_thru_is_52_bytes[sizeof(CAM_PASS_THRU) == 52 ? 1 : -1];
#define CAM_DIR_NONE 0xc0
#define CAM_AUTOSNS_VALID 0x80
#define DCMD_CAM_PASS_THRU ((int)0xc0340c07)
#endif
