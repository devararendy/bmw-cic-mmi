# CarPlay port DSP decoder (third party, binaries)

From the CIC CarPlay port package `cic_cpl-2026.12.9` (CPPlugin 2026.12.9), used in this
project with its author's permission. Credit for these files goes to that author.

| File | What it is | Change |
|---|---|---|
| `h264blob_2363004.bin` | DSP H.264 decoder `c64avc v0.1.0 High` for the C1A DSP image | none |
| `h264blob.bin` | same, for the C13 DSP image (2356132-20100420) | none |
| `dspload` | links the blob into the car's DVD DSP image (`dspload image/blob/patch`) | blob path `/mnt/hbdebug/cpl/h264blob.bin` -> `/mnt/hbdebug/aap/h264blob.bin` (same length) |

Host side (mailbox host block, SEI, flips) is our own code: `src/cicaalive/cpr.inc`,
contract notes in `docs/CPL_INTEGRATION.md`.
