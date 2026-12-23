/* Getting the CIC's USB back when it hangs (aa_usb_recover.c, from the CarPlay port). */
#ifndef AA_USB_RECOVER_H
#define AA_USB_RECOVER_H
#include "aa_core.h"

/* One log line with the EHCI controller's PCI status, command, status and port registers. Only reads. */
void aa_ehci_log(aa_log_fn lg, const char *when);
/* Ends io-usb with its controllers at rest: SIGTERM, and if it does not end, SIGKILL with the controllers'
 * bus mastering off and then a reset of each. 0 = gone and the controllers quiet. Every io-usb connection of
 * this process is dead after it: disconnect them before aa_iousb_start(). */
int aa_iousb_stop(aa_log_fn lg);
/* Starts io-usb as the CIC's starter does and waits for its name. 0 or -1. */
int aa_iousb_start(aa_log_fn lg);
#endif
