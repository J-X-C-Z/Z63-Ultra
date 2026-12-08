#ifndef Z63_FW_ADDRS_H
#define Z63_FW_ADDRS_H

/*
 * Nikon Z6III EG firmware virtual addresses (VA = file_offset + 0x40160000).
 * Select target firmware via -DZ63_FW_200 or -DZ63_FW_201.
 * All addresses are verified in Z-Firmware-Analysis/docs/Z6_3/.
 */

#if !defined(Z63_FW_200) && !defined(Z63_FW_201)
#define Z63_FW_200 1
#endif

#if defined(Z63_FW_200)
  #define Z63_FW_TAG "C2.00"

  /* C30/C15 HSFC & NEF gating */
  #define Z63_VA_HSFC_PRED_SUB       0x403BDDC8ULL
  #define Z63_VA_HSFC_PRED_CMP       0x403BDDCCULL
  #define Z63_VA_EFF_CB_HS_SUB       0x40EC1D94ULL
  #define Z63_VA_EFF_CB_HS_CMP       0x40EC1D9CULL
  #define Z63_VA_QUAL_EFF_SUB        0x40EC1384ULL
  #define Z63_VA_QUAL_EFF_CCMP       0x40EC138CULL

  /* Gyro / e-VR msg10 / Video filename / 90 kHz PTS */
  #define Z63_VA_EVR_MSG10           0x41025120ULL
  #define Z63_VA_DCF_NAME_ENTRY      0x408BC128ULL
  #define Z63_VA_DCF_DIR_WRAP        0x408BCB44ULL
  #define Z63_VA_PTS_ACCUM           0x40C461C8ULL
  #define Z63_VA_PTS_WRITE           0x40C4563CULL

  /* Display / OSD */
  #define Z63_VA_JPEG_CB_REG         0x4074BF4CULL
  #define Z63_VA_DISPLAY_LOOP        0x4074B630ULL

#elif defined(Z63_FW_201)
  #define Z63_FW_TAG "C2.01"

  /* C30/C15 HSFC & NEF gating */
  #define Z63_VA_HSFC_PRED_SUB       0x403BDDC8ULL
  #define Z63_VA_HSFC_PRED_CMP       0x403BDDCCULL
  #define Z63_VA_EFF_CB_HS_SUB       0x40EC1DBCULL
  #define Z63_VA_EFF_CB_HS_CMP       0x40EC1DC4ULL
  #define Z63_VA_QUAL_EFF_SUB        0x40EC13ACULL
  #define Z63_VA_QUAL_EFF_CCMP       0x40EC13B4ULL

  /* Gyro / e-VR msg10 / Video filename / 90 kHz PTS */
  #define Z63_VA_EVR_MSG10           0x4102533CULL
  #define Z63_VA_DCF_NAME_ENTRY      0x408BC474ULL
  #define Z63_VA_DCF_DIR_WRAP        0x408BCE90ULL
  #define Z63_VA_PTS_ACCUM           0x40C461C8ULL
  #define Z63_VA_PTS_WRITE           0x40C4563CULL

  /* Display / OSD */
  #define Z63_VA_JPEG_CB_REG         0x4074C21CULL
  #define Z63_VA_DISPLAY_LOOP        0x4074B900ULL
#endif

#endif /* Z63_FW_ADDRS_H */
