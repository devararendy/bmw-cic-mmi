/* Shared paths and switches. Every component (plugin, libcicaa, cicaalive,
 * dspload) uses only these. Nothing under AAP_DIR is written at runtime except
 * logs (only while AAP_LOGS_ON exists, "Logging" button) and the small mode files of
 * the plugin's buttons (aaaudio.on, autoconnect.on). */
#ifndef AAP_PATHS_H
#define AAP_PATHS_H
#define AAP_VERSION   "1.1.3"
#define AAP_DIR       "/mnt/hbdebug/aap"            /* HDD: binaries + certificate (installer) */
#define AAP_HD_ON   AAP_DIR "/hd.on" /* installed after a verified C1A or C13 HD patch */
#define AAP_SD_ONLY "/dev/shmem/aap.sd-only" /* retry SD on next connection until reboot */
#define AAP_LOADED  "/dev/shmem/aap.loaded"  /* plugin created in this boot (RAM): installer's connector check */
#define AAP_LOADER  "/dev/shmem/aap.loader"  /* the flash shim: libaahmi.so loaded, or why not yet (RAM) */
#define AAP_LOGS_ON   AAP_DIR "/logs.on"            /* exists = logging enabled */
#define AAP_LOGDIR    AAP_DIR "/logs"               /* log files (only when enabled) */
#define AAP_AUTO_ON   AAP_DIR "/autoconnect.on"     /* exists = autoconnect (menu button; default off) */
#define AAP_AAUDIO_ON AAP_DIR "/aaaudio.on"         /* exists = AA audio over USB (music DSP); missing = BT audio */
#define AAP_LIB       AAP_DIR "/libcicaa.so"
#define AAP_LIVE      AAP_DIR "/cicaalive"
#define AAP_DSPLOAD   AAP_DIR "/dspload"
#define AAP_AADSP     AAP_DIR "/aadsp"              /* music DSP (dra300) helper: PCM writer, AUX-in 0x80 -> decoder 3 */
#define AAP_DSP_IMG   AAP_DIR "/dvd_dm642_aa.bin"   /* DSP image patched at install from the car's own copy */
#define AAP_DSP_ORIG  "/mnt/EFS_RO/DSP/DM642/dvd_dm642.bin"
#define AAP_STOP      "/dev/shmem/aap.stop"         /* RAM: asks cicaalive to stop */
#define AAP_CAM_FLAG  "/dev/shmem/aap.cam"          /* RAM: HmiMain shows its camera view (step B: L1 given back) */
#define AAP_L1_SHM    "/dev/shmem/aap.l1"           /* plugin -> cicaalive: "AAL1 n stride bus0 bus1 bus2" (L1 UYVY surfaces) */
#define AAP_ST_SHM    "/dev/shmem/aap.st"           /* cicaalive -> plugin: "AAST vram_off session" (DSP status block) */
#define AAP_PARK_FLAG "/dev/shmem/aap.park"         /* RAM: AA left but kept running (fastswitch): L1 given back */
#define AAP_SEED      "/dev/shmem/aap.seed"         /* RAM: entropy chaining (CIC has no /dev/random) */
/* Optional read-only overrides (never created by the plugin): */
#define AAP_KEYMAP    AAP_DIR "/keymap.txt"         /* lines "cic_key android_key" */
#define AAP_VLEAD_TXT AAP_DIR "/vlead_ms.txt"       /* video lead in ms */
/* Video layout requested from the phone: 800x480 stream, AA draws its UI in a 720x360
 * area. width/height margin shrink the UI area, ui_config.margins (bottom/right) place
 * it in the top-left corner, so the plugin crops exactly (0,0,720,360).
 * Why 720 wide: the DM642 DVD decoder outputs at most 720 columns; with 800 columns the
 * right 80 were cut off (and full 800-px decoding needs more DSP patches, tested: heavy
 * white/black line noise). 720x360 + the AA status bar at the side looked best in the
 * car (sharp, no letterbox); 640x320/640x400 variants were less sharp.
 * The source rectangle is scaled 4:3 horizontally to 960x480 so the picture is not
 * distorted on the 1280x480 (wide pixel) CIC display. */
#define AAP_MARGIN_W  80
#define AAP_MARGIN_H  120
#define AAP_DPI       140
#define AAP_UI_MARGIN_BOTTOM 120
#define AAP_UI_MARGIN_RIGHT  80
/* sx sy sw sh (crop in the 800x480 stream), dx dy dw dh (on the 1280x480 display).
 * x = 256 leaves the CIC's left arc/menu column visible and centres the picture. */
#define AAP_GEOM_NORMAL     {0, 0, 720, 360, 256, 0,  960, 480}   /* CIC menu/arcs visible on the left */
/* Video lead: PTS = arrival + lead. Car tests: 50 ms gives clearly the most direct
 * response; 150/300 ms only add latency (the DSP shows frames in its own clock anyway).
 * vlead_ms.txt can still raise it. */
#define AAP_VLEAD_MS  50    /* user 2026-12-15: 50 (the port uses 150) */
/* cicaa_input(kind, code, value) kinds (plugin -> libcicaa queue) */
#define CICAA_IN_KEY      1   /* code = Android keycode, value 1 down / 0 up */
#define CICAA_IN_REL      2   /* rotary: code 65536, value = signed steps */
#define CICAA_IN_BYEBYE   7   /* Disconnect button: end the AA session properly */
#define CICAA_IN_LOCATION 9   /* code = latitude, value = longitude, CIC units (2^32 = 360 deg) */
#define AAP_GEOM_TXT  AAP_DIR "/geom.txt"           /* "sx sy sw sh dx dy dw dh": overrides the built-in geometry */
#define AAP_VIDEO_TXT AAP_DIR "/video.txt"          /* "margin_w margin_h [dpi]" asked from the phone */
#define AAP_MICVOICE_TXT AAP_DIR "/mic_voice.txt"   /* "N": fixed FACBMIC mic voice; "N auto": last auto-detected */
#define AAP_HMI_PROFILE AAP_DIR "/hmi_profile.txt"  /* written by the plugin: HmiMain profile name or UNKNOWN */
#define AAP_DRIVER_TXT AAP_DIR "/driver.txt"        /* "left" (default) or "right": driver seat */
#define AAP_GPS_TXT   AAP_DIR "/gps.txt"            /* "off": do not send the CIC position to the phone */
#endif
