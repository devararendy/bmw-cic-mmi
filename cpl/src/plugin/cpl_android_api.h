/* "Android Screen", a Multimedia entry of its own (CPAndroid.so in flash), run by CarPlay's engine in libcicplay.so.
 * CPAndroid.so finds CPPlugin.so's cpl_android_ops() with dlsym; that loads and binds libcicplay as Connect does and
 * hands on libcicplay's cicplay_android_ops(). C linkage; 0 = not available. */
#ifndef CPL_ANDROID_API_H
#define CPL_ANDROID_API_H
#define CPL_ANDROID_API_VERSION 1
/* Its page's, models' and events' ids are CarPlay's plus this (CPAndroid.xml): libcicplay adds it (page_id). */
#define CPL_ANDROID_IDS 100
typedef struct cpl_android_ops_t {
    int version;
    void (*page_open)(void *app);      /* its page came up: the button texts in the page language */
    void (*connect)(void *app);
    void (*disconnect)(void *app);     /* ends the running session, CarPlay's too */
    void (*on_keys)(const unsigned *values, unsigned valid);
    void (*on_focus)(int gained, int has_val);
    void (*on_visible)(int vis);
    void (*gone)(void *app);           /* the entry is destroyed */
} cpl_android_ops_t;
typedef const cpl_android_ops_t *(*cicplay_android_ops_fn)(void);
typedef const cpl_android_ops_t *(*cpl_android_ops_fn)(int load);   /* load 0: only if libcicplay is loaded already */
#endif
