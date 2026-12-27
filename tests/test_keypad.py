"""Check the real matrix scan decoder against printed key legends."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
root = Path(__file__).resolve().parents[1]
source = (root / 'src/matrix.c').read_text()
function = 'static uint16_t decode_scan(uint32_t raw) {' + source.split('static uint16_t decode_scan(uint32_t raw) {', 1)[1].split('\n}', 1)[0] + '\n}'
harness = '#include "keypad.h"\n#include <assert.h>\n#include <string.h>\n' + function + '''
int main(void) {
    const char *old_keys = "147*2580369#ABCD";
    const char *new_keys = "1234567890*#ABCD";
    assert(decode_scan(0xffffu) == 0);
    assert(decode_scan(0) == 0xffffu);
    for (unsigned old = 0; old < 16; ++old) {
        unsigned bit = (3u - old % 4u) * 4u + old / 4u;
        unsigned logical = (unsigned)(strchr(new_keys, old_keys[old]) - new_keys);
        assert(decode_scan(0xffffu ^ (1u << bit)) == (1u << logical));
        assert(keypad_label(logical) == old_keys[old]);
    }
}
'''
with tempfile.TemporaryDirectory(prefix='pvs-keypad-test-') as directory:
    c, exe = Path(directory) / 'test.c', Path(directory) / 'test'
    c.write_text(harness)
    subprocess.run(shlex.split(os.environ.get('CC', 'cc')) + ['-std=c11','-Wall','-Wextra','-Werror','-I'+str(root/'include'),str(c),'-o',str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('PASS: 16 physical keys match printed legends')
