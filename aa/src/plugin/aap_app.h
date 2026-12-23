#ifndef AAP_APP_H
#define AAP_APP_H
namespace bmw {
class IDispatcher;
class Bundle;
class Parcel {
public:
    explicit Parcel(bool);          /* libCoreFramework: one bool value (component property) */
    ~Parcel();                      /* libAppFramework */
private:
    unsigned int reserved[64];      /* native object is ~20 bytes */
};
class Variant { public: unsigned int type() const; };
template <class K, class V> class Map {
public:
    void* getAssocAt(const K&, unsigned int&) const;
};
template <class T> class BasicString {
public:
    explicit BasicString(const T*);
    BasicString(const BasicString&);
    ~BasicString();
    const T* c_str() const;
    unsigned int length() const;
private:
    T* data;
};
/* Verified layout: operator() == stub(object, parcel). object != 0. */
template <class R, class A1, class A2, class A3, class A4> class Delegate {
public:
    void* object;
    R (*stub)(void*, A1);
};
class PluginApp {
public:
    void updateModel(unsigned, bool);
    void updateModel(unsigned, int);
    PluginApp(IDispatcher&, BasicString<char>, const Bundle& dependencies, const Bundle& parameters);
    void addHandler(unsigned, const Delegate<bool, const Parcel&, void, void, void>&);
    /* addHandlerWithMap is resolved at run time (map_handlers_init): the 2010 framework
       (E90 C13, B1009) does not have it. */
    void addHandler(unsigned, unsigned, const Delegate<bool, const Parcel&, void, void, void>&);
    void updateModel(unsigned, const char*);
    void updateModel(unsigned, const BasicString<unsigned short>&);
    void triggerEvent(unsigned);
    void setProperty(unsigned component, unsigned property, const Parcel&);
private:
    unsigned int reserved[128];   /* deliberately oversized (native layout >= 268 B) */
};
}

typedef bmw::Delegate<bool, const bmw::Parcel&, void, void, void> Handler;
typedef char delegate_must_be_two_words[sizeof(Handler) == 8 ? 1 : -1];

/* IDs must match AAPlugin.xml. 185 and 204 keep their numbers from the first release
 * but have new jobs (185 was Logs, 204 the toolbar Back button of the AA page). */
enum {
    ACTION_BACK_MAIN = 3,          /* hmiAction -> page 10 */
    ACTION_CONNECT = 181, ACTION_LOGS = 204, ACTION_DISCONNECT = 187,
    ACTION_AUDIO = 189, ACTION_AUTO = 191,
    MODEL_STATUS = 186, MODEL_AUDIO_ON = 246, MODEL_LOGS_ON = 247, MODEL_AUTO_ON = 248,
    BTN_DISCONNECT = 15,           /* AAPlugin.xml button id of Disconnect */
    MODEL_BTN_FIRST = 240,
    PAGE_MAIN = 10, PAGE_MAIN_FIRST = 11,
    AA_SCREEN = 210, AA_KEYS = 211,
    EVENT_OPEN_AA = 202, EVENT_MAIN = 206
};

// ABI v2 (aap_hmi_v2). The loader owns PluginApp and the five XML actions.
// run: post fn(arg) to the HMI thread through the executor of ProcUnit pu (captured by the loader at create);
// any thread; 0 when the build or the executor is not verified (nothing posted).
struct AapHmi {
    void (*start)(bmw::PluginApp*);
    bool (*stop)(void*);
    bool (*action)(unsigned, void*, const bmw::Parcel&);
    int (*run)(void (*fn)(void*), void* arg, void* pu);
};
#endif
