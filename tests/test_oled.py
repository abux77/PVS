"""Exercise actual OLED driver: bounded transfers, dirty tracking and failures."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='pvs-oled-test-') as tmp:
    path = Path(tmp)
    (path/'pico').mkdir(); (path/'hardware').mkdir()
    (path/'pico/stdlib.h').write_text('''#pragma once
#include <stdint.h>
#include <stdbool.h>
#define GPIO_FUNC_I2C 3
extern uint32_t fake_time;
static inline uint32_t time_us_32(void) {return fake_time;}
static inline void gpio_set_function(unsigned p,unsigned f) {(void)p;(void)f;}
static inline void gpio_pull_up(unsigned p) {(void)p;}
''')
    (path/'test.c').write_text('''#include "oled.h"
#include "oled_font.h"
#include "oled_logo.h"
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
uint32_t fake_time;
static unsigned calls, data_calls, page, column, cur_sda, cur_scl, init_calls;
static uint8_t ram[1024], setup_remap, setup_comdir;
static int mode;
static bool fail, inverted, deinited;
bool oled_i2c_init(unsigned sda, unsigned scl) {
    ++init_calls;
    cur_sda = sda;
    cur_scl = scl;
    deinited = false;
    return mode != 3;
}
void oled_i2c_deinit(void) { deinited = true; }
int oled_i2c_write(uint8_t addr,const uint8_t *data,size_t n,unsigned timeout) {
    ++calls;
    assert(timeout==2000 && n<=28);
    if (mode==1 || fail) return -1;
    if (mode==0 && !(cur_sda==15 && cur_scl==14 && addr==0x3c)) return -1;
    if (mode==2 && !(cur_sda==15 && cur_scl==14 && addr==0x3d)) return -1;
    if (mode==4 && !(cur_sda==14 && cur_scl==15 && addr==0x3c)) return -1;
    if (mode==5 && !(cur_sda==16 && cur_scl==17 && addr==0x3c)) return -1;
    if (n==27 && data[0]==0 && data[1]==0xae) {
        setup_remap = data[13];
        setup_comdir = data[14];
    }
    if (n==2 && data[0]==0 && (data[1]==0xa7 || data[1]==0xa6)) inverted=data[1]==0xa7;
    if (n==4 && data[0]==0) {
        page=data[1]-0xb0;
        column=(data[2]&15) | ((data[3]&15)<<4);
    }
    if (data[0]==0x40) {
        assert(n==17 && page<8 && column<=112);
        memcpy(ram+page*128+column,data+1,16);
        ++data_calls;
    }
    return (int)n;
}
int main(int argc,char **argv) {
    assert(argc==2);mode=argv[1][0]-'0';
    for(unsigned c='0';c<='9';++c) assert(oled_font[c-32].width==oled_font['0'-32].width);
    oled_init();
    unsigned initial=calls;
    oled_show("NORMAL","SPEED 255","PITCH 255");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    if (mode==1 || mode==3) {
        if (mode==1) assert(init_calls==3 && deinited);
        assert(calls==initial && data_calls==0);
        uint8_t virtual_frame[1024]; bool polarity;
        assert(!oled_copy_display(virtual_frame,&polarity) && !polarity);
        unsigned lit=0; for(unsigned i=0;i<1024;++i) if(virtual_frame[i]) ++lit;
        assert(lit>100);
        oled_notice("PRESET","LOADED");
        assert(!oled_copy_display(virtual_frame,&polarity) && polarity);
        assert(calls==initial);
        return 0;
    }
    if (mode==0 || mode==2) {
        assert(init_calls==1 && cur_sda==15 && cur_scl==14 && setup_remap==0xa1 && setup_comdir==0xc8);
    } else if (mode==4) {
        assert(init_calls==2 && cur_sda==14 && cur_scl==15 && setup_remap==0xa1 && setup_comdir==0xc8);
    } else if (mode==5) {
        assert(init_calls==3 && cur_sda==16 && cur_scl==17 && setup_remap==0xa0 && setup_comdir==0xc0);
    }
    assert(data_calls==64);
    assert(!memcmp(ram,oled_boot_logo,sizeof ram));
    uint8_t snapshot[1024]; bool polarity;
    assert(oled_copy_display(snapshot,&polarity));
    assert(!polarity && !memcmp(snapshot,ram,sizeof ram));
    oled_notice("BANK 3","LOADED");
    fake_time=3000000;oled_task();
    assert(!inverted && !memcmp(ram,oled_boot_logo,sizeof ram));
    fake_time+=100000;oled_task();
    oled_show("NORMAL","SPEED 255","PITCH 255");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(memcmp(ram,oled_boot_logo,sizeof ram));
    unsigned lit=0;
    for(unsigned i=0;i<1024;++i) if(ram[i]) ++lit;
    assert(lit>100);
    unsigned steady=calls;
    uint32_t steady_rev=oled_display_revision();
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(calls==steady && oled_display_revision()==steady_rev);
    oled_show("NORMAL","SPEED 255","PITCH 255");fake_time+=1000;oled_task();
    assert(calls==steady && oled_display_revision()==steady_rev);
    oled_show_locked("DELAY","0540 MS","FDBK 085%");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(ram[0]==0xff && ram[127]==0xff && ram[128]==0xff && ram[255]==0xff);
    assert(ram[256]==0x0f && ram[383]==0x0f);
    assert(ram[33] != 0xff && ram[128 + 33] != 0xff); /* Full-size DELAY title cut out of banner. */
    assert(ram[121] != 0xff && ram[128 + 118] != 0xff && ram[128 + 124] != 0xff); /* Far-right padlock. */
    uint8_t locked_frame[1024]; memcpy(locked_frame, ram, sizeof locked_frame);
    oled_show_locked("CHROMATIC","SPEED 072","PITCH 096");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(ram[128 + 7] != 0xff && ram[128 + 116] == 0xff && ram[128 + 117] == 0xff && ram[128 + 118] != 0xff);
    oled_show_locked("XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXEXCESS","SPEED 072","PITCH 096");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(ram[128 + 116] == 0xff && ram[128 + 117] == 0xff && ram[128 + 118] != 0xff);
    oled_show("DELAY","0540 MS","FDBK 085%");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(memcmp(locked_frame, ram, sizeof ram) && ram[0]==0x00);
    oled_message("PRESET","LOADED","");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    uint8_t normal[1024]; memcpy(normal,ram,sizeof normal);
    unsigned previous_calls=calls, previous_data=data_calls;
    uint32_t before_invert_rev=oled_display_revision();
    oled_notice("PRESET","LOADED");
    oled_task(); /* No time advance: inversion bypasses chunk pacing. */
    assert(inverted && calls==previous_calls+1 && data_calls==previous_data && oled_display_revision()!=before_invert_rev);
    assert(oled_copy_display(snapshot,&polarity));
    assert(polarity && !memcmp(snapshot,ram,sizeof ram));
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(!memcmp(normal,ram,sizeof normal) && data_calls==previous_data);
    previous_calls=calls;
    oled_message("PRESET","LOADED","");
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(!inverted && calls==previous_calls+1 && data_calls==previous_data);
    assert(!memcmp(normal,ram,sizeof normal));
    const char *phrases[10] = {"We are","information","a, e, i","TIYNIY TAYNIY GAYAENTS","black cars","six","our next song is","i love my calculator","phrase 2, button 11","bisector"};
    oled_bank_list(2, phrases, 10, 0, 0);
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    uint8_t bank_top[1024]; memcpy(bank_top, ram, sizeof bank_top);
    lit=0; for(unsigned i=0;i<1024;++i) if(bank_top[i]) ++lit;
    assert(lit>200);
    oled_bank_list(2, phrases, 10, 99, 50); /* Out-of-range scroll clamps cleanly. */
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(memcmp(bank_top, ram, sizeof ram));
    oled_bank_list(10, NULL, 0, 0, 0);
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    steady=calls;
    oled_show("XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXEXCESS",NULL,"");fail=true;
    fake_time+=1000;oled_task();
    assert(calls==steady+1);
    for (unsigned i=0;i<100;++i) {fake_time+=1000;oled_task();}
    assert(calls==steady+1);
    assert(!oled_copy_display(snapshot,&polarity));
}
''')
    exe = path/'test'
    subprocess.run(shlex.split(os.environ.get('CC','cc'))+['-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+tmp,'-I'+str(root/'include'),'-I'+str(root/'src'),str(root/'src/oled.c'),str(path/'test.c'),'-o',str(exe)],check=True)
    for mode in ('0','1','2','3','4','5'):
        subprocess.run([str(exe),mode],check=True)
print('PASS: OLED dirty updates, bounds, pinout/orientation auto-detect and absent/failing bus')
