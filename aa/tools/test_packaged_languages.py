"""Exercise the packaged language loader without a CIC."""
import subprocess
import tempfile
from pathlib import Path
from build import SRC, build_translations

with tempfile.TemporaryDirectory() as tmp:
    b = Path(tmp)
    flags = build_translations(b)
    data = (b / 'texts.bin').read_bytes()
    code = r'''
#include <fcntl.h>
#include <unistd.h>
#include <cassert>
#include <cstring>
#define AAP_DIR "."
#include "aap_i18n.h"
int main(int argc, char**) {
    g_lang = AAP_ES;
    assert(!strcmp(tr("Connect"), "Connect"));
    if (argc > 1) {
        assert(!aap_load_texts());
        assert(!strcmp(tr("Connect"), "Connect"));
        return 0;
    }
    assert(aap_load_texts());
    unlink("texts.bin");
    assert(aap_load_texts());
    const char* p = aap_text_data;
    for (unsigned i = 0; i < sizeof kAapTexts / sizeof kAapTexts[0]; ++i) {
        const char* key = p;
        for (int l = 0; l < AAP_LANGS; ++l) {
            g_lang = l;
            assert(!strcmp(tr(key), p));
            p += strlen(p) + 1;
        }
    }
    assert(p == aap_text_data + sizeof aap_text_data);
    assert(!strcmp(tr("unknown"), "unknown"));
}
'''
    exe = b / 'lang.exe'
    subprocess.run(['g++', '-std=c++98', *flags, '-I', SRC/'plugin', '-x', 'c++', '-', '-o', exe],
                   input=code.encode(), check=True)
    subprocess.run([exe], cwd=b, check=True)
    for bad in (None, b'', data[:-1], data+b'x', b'X'+data[1:]):
        if bad is not None:
            (b/'texts.bin').write_bytes(bad)
        subprocess.run([exe, 'bad'], cwd=b, check=True)
    print('PASS all translations and fallback')
