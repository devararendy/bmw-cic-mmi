/* L1 route of the AA plugin (aa_l1.c): the CarPlay port's l1_layer.c inside HmiMain owns hardware layer L1;
 * the DSP (src/aargb) writes UYVY into its three surfaces, a flip thread here shows each picture.
 * cicaalive gets the surfaces' bus addresses from AAP_L1_SHM and publishes its DSP status block in AAP_ST_SHM. */
#ifndef AA_L1_H
#define AA_L1_H
#ifdef __cplusplus
extern "C" {
#endif
extern volatile int aal1_logs;       /* plugin.log enabled */
int aal1_start(void);                 /* HMI thread, before cicaalive starts: surfaces, hook, flip thread. 0 ok */
void aal1_take(void);                 /* the plugin showed its list {29}: L1 is ours (waits for the first picture) */
void aal1_assert(void);               /* right after a show list of the plugin's own */
void aal1_handback(const char *why);  /* the screen goes back (menu, camera, end); idempotent */
void aal1_tick(void);                 /* HMI thread, every auto tick */
int aal1_hmi_list(int *cids, int max); /* HmiMain's last display-0 show list */
int aal1_state(void);                  /* L1ST_* (l1_layer.h): 3 = blocked by HmiMain's cid 28 */
unsigned long aal1_flips(void);       /* pictures flipped onto L1 so far */
unsigned long aal1_hmi_shows(void);   /* HmiMain's show lists on display 0 so far (the hook) */
#ifdef __cplusplus
}
#endif
#endif
