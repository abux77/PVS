"""Exercise USB MSC SCSI start/stop eject handling across Windows/macOS/Linux semantics."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='pvs-usb-msc-') as tmp:
    path = Path(tmp)
    (path/'tusb.h').write_text('''#pragma once
#include <stdbool.h>
#include <stdint.h>
#define SCSI_SENSE_NOT_READY 2
#define SCSI_SENSE_MEDIUM_ERROR 3
#define SCSI_SENSE_ILLEGAL_REQUEST 5
void tud_task(void);
bool tud_cdc_connected(void);
uint32_t tud_cdc_available(void);
uint32_t tud_cdc_read(void *buf, uint32_t n);
uint32_t tud_cdc_write_available(void);
uint32_t tud_cdc_write(const void *buf, uint32_t n);
void tud_cdc_write_flush(void);
void tud_msc_set_sense(uint8_t lun, uint8_t sense_key, uint8_t add_sense_code, uint8_t add_sense_qualifier);
''')
    (path/'test.c').write_text('''#include "storage.h"
#include "pvs.h"
#include "oled.h"
#include "midi.h"
#include "flash_disk.h"
#include "tusb.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject);
int32_t tud_msc_scsi_cb(uint8_t lun, const uint8_t command[16], void *buffer, uint16_t size);

static bool host_ready;
static unsigned ejects, syncs;

void tud_task(void) {}
bool tud_cdc_connected(void) { return false; }
uint32_t tud_cdc_available(void) { return 0; }
uint32_t tud_cdc_read(void *b, uint32_t n) { (void)b; (void)n; return 0; }
uint32_t tud_cdc_write_available(void) { return 0; }
uint32_t tud_cdc_write(const void *b, uint32_t n) { (void)b; (void)n; return 0; }
void tud_cdc_write_flush(void) {}
void tud_msc_set_sense(uint8_t l, uint8_t k, uint8_t c, uint8_t q) { (void)l;(void)k;(void)c;(void)q; }
void midi_task(void) {}
void pvs_bank_read(pvs_bank_state_t *s) { memset(s, 0, sizeof *s); }
bool pvs_phrase_chunk(unsigned k, unsigned c, pvs_phrase_chunk_t *p) { (void)k;(void)c;(void)p; return false; }
void pvs_controls_read(pvs_controls_t *s) { memset(s, 0, sizeof *s); }
void pvs_pots_read(pvs_pots_t *s) { memset(s, 0, sizeof *s); }
const char *pvs_controls_set(const char *p, uint32_t v) { (void)p;(void)v; return "ok"; }
const char *pvs_trigger_key(unsigned k) { (void)k; return "ok"; }
void pvs_request_bootsel(void) {}
bool oled_copy_display(uint8_t p[1024], bool *i) { memset(p, 0, 1024); *i = false; return false; }
uint32_t oled_display_revision(void) { return 1; }
bool storage_is_ready(void) { return !host_ready; }
bool storage_edit_active(void) { return host_ready; }
bool storage_host_ready(void) { return host_ready; }
bool storage_host_eject(void) { if (!host_ready) return false; host_ready = false; ++ejects; return true; }
void storage_service_remount(void) {}
storage_diagnostics_t storage_get_diagnostics(void) { storage_diagnostics_t d = {0}; return d; }
bool flash_disk_read(uint32_t a, void *b, size_t n) { (void)a;(void)b;(void)n; return true; }
bool flash_disk_write(uint32_t a, const void *b, size_t n) { (void)a;(void)b;(void)n; return true; }
bool flash_disk_sync(void) { ++syncs; return true; }

int main(void) {
    /* Non-zero LUN rejected. */
    host_ready = true;
    assert(!tud_msc_start_stop_cb(1, 0, false, true));
    assert(host_ready && ejects == 0);

    /* Power-management transitions (power_condition != 0) must not eject. */
    assert(tud_msc_start_stop_cb(0, 2, false, false));
    assert(host_ready && ejects == 0);

    /* Start / load does not eject. */
    assert(tud_msc_start_stop_cb(0, 0, true, false));
    assert(tud_msc_start_stop_cb(0, 0, true, true));
    assert(host_ready && ejects == 0);

    /* Windows/macOS/Linux eject: START=0, LOEJ=1. */
    assert(tud_msc_start_stop_cb(0, 0, false, true));
    assert(!host_ready && ejects == 1);

    /* Linux udisks2 PowerOff / Safely Remove: START=0, LOEJ=0. */
    host_ready = true;
    assert(tud_msc_start_stop_cb(0, 0, false, false));
    assert(!host_ready && ejects == 2);

    /* SYNCHRONIZE CACHE (10) flushes while ready, fails once ejected. */
    uint8_t sync_cmd[16] = {0x35};
    assert(tud_msc_scsi_cb(0, sync_cmd, NULL, 0) == -1);
    host_ready = true;
    assert(tud_msc_scsi_cb(0, sync_cmd, NULL, 0) == 0 && syncs == 1);
}
''')
    exe = path/'test'
    subprocess.run(shlex.split(os.environ.get('CC', 'cc')) + [
        '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
        '-I' + tmp, '-I' + str(root/'include'),
        str(root/'src/storage_usb.c'), str(path/'test.c'), '-o', str(exe)
    ], check=True)
    subprocess.run([str(exe)], check=True)
print('PASS: USB MSC START/STOP eject handling (LOEJ=1, LOEJ=0, power_condition filtering)')
