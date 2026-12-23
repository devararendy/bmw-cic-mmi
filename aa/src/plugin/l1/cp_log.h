/* Log shim for l1_layer.c (taken from the bmw-cic-mmi CarPlay port): its LOGx calls go to plugin.log. */
#ifndef CP_LOG_H
#define CP_LOG_H
void aal1_logf(char lvl, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define LOGI(tag, ...) aal1_logf('I', tag, __VA_ARGS__)
#define LOGW(tag, ...) aal1_logf('W', tag, __VA_ARGS__)
#define LOGE(tag, ...) aal1_logf('E', tag, __VA_ARGS__)
#define LOGD(tag, ...) aal1_logf('D', tag, __VA_ARGS__)
#endif
