// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host tests of the battery manager codec, refresh cycle and power source mapping (package/ShengBattmgr.c) against a scripted firmware.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ShengBattmgr.h"
#include "../ShengPowerPolicy.h"

_Static_assert(SHENG_BATTMGR_CHARGE_LIMIT_MIN == SHENG_CHARGE_LIMIT_MIN, "charge limit min mismatch");
_Static_assert(SHENG_BATTMGR_CHARGE_LIMIT_MAX == SHENG_CHARGE_LIMIT_MAX, "charge limit max mismatch");
_Static_assert(SHENG_BATTMGR_CHARGE_LIMIT_HYST == SHENG_CHARGE_LIMIT_HYST, "charge limit hyst mismatch");
_Static_assert(BmFields <= 64, "ShengBattmgr valid mask width exceeded");

static unsigned checks;
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1);} ++checks;} while (0)
static uint32_t le32(const uint8_t *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}
static void put32(uint8_t *p, uint32_t v) {p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);}

/* The scripted firmware: battery and USB property tables; a property marked failing answers with result 1. */
static int32_t battery[24], usb[8], board[256];
static uint32_t usb_set[8], usb_set_count, usb_set_result;
static uint32_t keyboard_set_count, keyboard_set_value, keyboard_set_result;
static uint32_t suspend_set_count, suspend_set_value, suspend_set_result;
static int suspend_apply_to_board = 1;
static uint32_t failing_usb = 0xffffffffu;
static int board_answers;  /* 0: the firmware refuses the board properties */
static uint32_t failing_battery = 0xffffffffu;
static unsigned asked_battery[24], asked_usb[8];
static uint32_t answer(const uint8_t *request, uint8_t *out)
{
    CHECK(le32(request) == SHENG_BATTMGR_OWNER && le32(request + 4) == SHENG_BATTMGR_TYPE_REQUEST && le32(request + 12) == 0);
    const uint32_t opcode = le32(request + 8), property = le32(request + 16);
    put32(out, SHENG_BATTMGR_OWNER); put32(out + 4, SHENG_BATTMGR_TYPE_REQUEST); put32(out + 8, opcode);
    put32(out + 12, property);
    if (opcode == SHENG_BATTMGR_OP_BATTERY_GET) {
        CHECK(property < 24);
        asked_battery[property]++;
        put32(out + 16, (uint32_t)battery[property]); put32(out + 20, property == failing_battery);
    } else if (opcode == SHENG_BATTMGR_OP_BOARD_GET) {
        CHECK(property < 256);
        put32(out + 16, (uint32_t)board[property]); put32(out + 20, !board_answers);
    } else if (opcode == SHENG_BATTMGR_OP_BOARD_SET) {
        if (property == SHENG_BATTMGR_KEYBOARD_PLUGIN) {
            keyboard_set_value = le32(request + 20);
            keyboard_set_count++;
            put32(out + 16, keyboard_set_value); put32(out + 20, keyboard_set_result);
        } else {
            CHECK(property == SHENG_BATTMGR_INPUT_SUSPEND);
            suspend_set_value = le32(request + 20);
            suspend_set_count++;
            if (!suspend_set_result && suspend_apply_to_board) board[SHENG_BATTMGR_INPUT_SUSPEND] = (int32_t)suspend_set_value;
            put32(out + 16, suspend_set_value); put32(out + 20, suspend_set_result);
        }
    } else if (opcode == SHENG_BATTMGR_OP_USB_SET) {
        CHECK(property < 8);
        usb_set[property] = le32(request + 20);
        usb_set_count++;
        if (!usb_set_result) usb[property] = (int32_t)usb_set[property];
        put32(out + 16, usb_set[property]); put32(out + 20, usb_set_result);
    } else {
        CHECK(opcode == SHENG_BATTMGR_OP_USB_GET && property < 8);
        asked_usb[property]++;
        put32(out + 16, (uint32_t)usb[property]); put32(out + 20, property == failing_usb);
    }
    return 24;
}
/* Runs a cycle to its end; returns the number of requests. */
static unsigned run_cycle(ShengBattmgr *b)
{
    uint8_t request[SHENG_BATTMGR_REQUEST_BYTES], reply[24], spare[24];
    unsigned n = 0;
    for (;;) {
        const uint32_t length = sheng_battmgr_next(b, request);
        if (!length) break;
        CHECK(length == 24);
        CHECK(sheng_battmgr_next(b, spare) == 0);  /* one in flight */
        answer(request, reply);
        const int r = sheng_battmgr_receive(b, reply, 24);
        ++n;
        if (r == BmCycleDone) break;
        CHECK(r == BmAnswer);
    }
    return n;
}

int main(void)
{
    ShengBattmgr b;
    ShengBatterySnapshot s;
    uint8_t enable[SHENG_BATTMGR_ENABLE_BYTES], reply[24], request[24];
    CHECK(sheng_battmgr_enable_request(enable) == 28);
    CHECK(le32(enable) == 32778 && le32(enable + 4) == 1 && le32(enable + 8) == 4 && le32(enable + 20) == 1 && le32(enable + 24) == 100);

    /* On battery: 87.5 %, 3.95 V, -812 mA, 29.5 C, 3200 of 8600 mAh, design 8800, 37 cycles, 6 h left, health Good, SOH 96 %. */
    battery[0] = 2; battery[1] = 1; battery[2] = 1; battery[4] = 8750; battery[5] = 96; battery[7] = 3950000; battery[9] = 812000; battery[13] = 2950;
    battery[15] = 3200000; battery[18] = 8600000; battery[17] = 8800000; battery[16] = 37; battery[21] = 6 * 3600; battery[20] = -1;
    usb[0] = 0;
    sheng_battmgr_init(&b);
    CHECK(sheng_battmgr_next(&b, request) == 0);  /* no cycle yet */
    sheng_battmgr_refresh(&b, 0);                  /* the first cycle reads the slow fields anyway */
    CHECK(run_cycle(&b) == BmFields && b.cycles_done == 1);
    CHECK((b.valid & (UINT64_C(1) << BmHealth)) && (b.valid & (UINT64_C(1) << BmSoh)));
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.present && !s.external && !s.charging && !s.fully_charged && !s.warn && !s.critical);
    CHECK(s.percent == 88 && s.charge_known && s.voltage_mv == 3950 && s.current_ma == -812 && s.temperature == 2950 && s.temperature_valid);
    CHECK(s.raw_mah == 3200 && s.full_mah == 8600 && s.design_mah == 8800 && s.cycles == 37);
    CHECK(s.time_to_empty_min == 360 && s.time_to_full_min == -1 && s.adapter_family == 0 && s.adapter_watts == 0);
    CHECK(s.health_valid && s.health == 1 && s.soh == 96 && s.max_capacity_percent == 96 && s.health_good);

    /* A plain refresh skips full, design, cycles, both cell authentications, health and SOH (7 slow fields). */
    memset(asked_battery, 0, sizeof asked_battery);
    sheng_battmgr_refresh(&b, 0);
    CHECK(run_cycle(&b) == BmFields - 7 && !asked_battery[1] && !asked_battery[5] && !asked_battery[16] && !asked_battery[17] && !asked_battery[18]);
    CHECK(asked_battery[13] && asked_battery[15] && asked_battery[20] && asked_battery[21] && !asked_battery[19] && !asked_battery[14]);
    sheng_battmgr_refresh(&b, 1);
    CHECK(run_cycle(&b) == BmFields && asked_battery[1] && asked_battery[5]);

    /* On a PD charger, charging: 9 V at 2.6 A in, 23 W; then full. */
    battery[0] = 1; usb[0] = 1; usb[6] = 6; usb[1] = 9000000; usb[3] = -2600000; battery[9] = -2400000; battery[20] = 1800;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.external && s.charging && !s.fully_charged && s.current_ma == 2400 && s.time_to_full_min == 30);
    CHECK(s.adapter_family == 0xe000400au && s.adapter_mv == 9000 && s.adapter_ma == 2600 && s.adapter_watts == 23);
    battery[0] = 4; battery[4] = 10000;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.fully_charged && !s.charging && s.percent == 100);
    usb[6] = 2;  /* a dedicated charging port */
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.adapter_family == 0xe0004004u);

    /* Critical on battery at 2 %. */
    usb[0] = 0; battery[0] = 2; battery[4] = 180;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 2 && s.critical);

    /* A failing property is an error and stays invalid; the cycle goes on. */
    failing_battery = 13;
    const uint32_t errors_before = b.errors;  /* the eight board properties this firmware refuses count too */
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(b.errors == errors_before + 9 && s.temperature == 0 && !((b.valid >> BmTemperature) & 1));
    failing_battery = 0xffffffffu;

    /* The fixed out-of-range temperature the firmware answers without a reading is no temperature. */
    battery[13] = 2000000;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(!s.temperature_valid && s.temperature == 0);
    battery[13] = -4500;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(!s.temperature_valid);
    battery[13] = 2950;

    /* With the fuel gauges answering, the charge is their remaining over full: (1000 + 1000) / (5000 + 4800) = 20 %, whatever the
     * capacity property says; a gauge that stops answering falls back to the property. */
    board_answers = 1;
    board[0x8a] = 1000; board[0x8b] = 5000; board[0xa6] = 1000; board[0xa7] = 4800;
    battery[4] = 100;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 20 && s.charge_known && !s.critical);
    board[0xa6] = 4800;  /* rounds: 5800 * 100 / 9800 = 59.18 */
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 59);
    board[0x8a] = 5000; board[0xa6] = 4900;  /* more than full reads 100 */
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 100);
    board_answers = 0;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 1 && s.charge_known && s.critical);
    battery[4] = 180;

    /* A timeout skips the field in flight. */
    sheng_battmgr_refresh(&b, 0);
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 16) == 0);
    sheng_battmgr_timeout(&b);
    CHECK(b.timeouts == 1 && !((b.valid >> BmStatus) & 1));
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 16) == 2);
    /* An answer to something else, a short one and another owner's are ignored and leave the request in flight. */
    const uint32_t ignored = b.ignored;
    answer(request, reply);
    put32(reply + 12, 9);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmIgnored);
    CHECK(sheng_battmgr_receive(&b, reply, 11) == BmIgnored);
    put32(reply, 32779);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmIgnored && b.ignored == ignored + 3);
    answer(request, reply);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
    /* A notification during the cycle runs another cycle right after it. */
    uint8_t note[16];
    put32(note, SHENG_BATTMGR_OWNER); put32(note + 4, SHENG_BATTMGR_TYPE_NOTIFY); put32(note + 8, SHENG_BATTMGR_OP_NOTIFICATION);
    put32(note + 12, 0x80);
    CHECK(sheng_battmgr_receive(&b, note, 16) == BmNotified && b.refresh_wanted);
    const uint32_t done = b.cycles_done;
    run_cycle(&b);
    CHECK(b.cycles_done == done + 1 && !b.refresh_wanted && b.cursor == 0 && !b.in_flight);
    run_cycle(&b);
    CHECK(b.cycles_done == done + 2 && sheng_battmgr_next(&b, request) == 0);
    /* With no cycle running, a notification starts one at once; the enable answer is recognized. */
    CHECK(sheng_battmgr_receive(&b, note, 16) == BmNotified && sheng_battmgr_next(&b, request) == 24);
    uint8_t enabled[24];
    memcpy(enabled, enable, 12);
    CHECK(sheng_battmgr_receive(&b, enabled, 24) == BmEnabled && b.enabled);
    /* A timeout on the last field ends the cycle. */
    sheng_battmgr_init(&b);
    sheng_battmgr_refresh(&b, 1);
    for (unsigned i = 0; i < BmFields; ++i) {CHECK(sheng_battmgr_next(&b, request) == 24); sheng_battmgr_timeout(&b);}
    CHECK(b.cycles_done == 1 && b.timeouts == BmFields && sheng_battmgr_next(&b, request) == 0);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(!s.present && !s.external && s.percent == 0 && s.time_to_empty_min == -1);

    /* Keyboard attachment precedes reads, coalesces changes and survives an in-flight older state. */
    sheng_battmgr_init(&b);
    CHECK(b.keyboard_wanted == -1 && b.keyboard_acked == -1 && b.keyboard_in_flight == -1);
    sheng_battmgr_keyboard(&b, 1);
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == 0x51 && le32(request + 16) == 0xe4 && le32(request + 20) == 1);
    CHECK(sheng_battmgr_next(&b, reply) == 0);
    sheng_battmgr_keyboard(&b, 0);  /* detach before the attach reply */
    answer(request, reply);
    put32(reply + 12, 0xe3);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmIgnored && b.keyboard_in_flight == 1);
    put32(reply + 12, 0xe4);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer && b.keyboard_acked == 1);
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 0);
    answer(request, reply);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer && b.keyboard_acked == 0);
    run_cycle(&b); run_cycle(&b);
    CHECK(b.keyboard_sets == 2 && keyboard_set_count == 2 && !keyboard_set_value);
    sheng_battmgr_keyboard(&b, 1); sheng_battmgr_keyboard(&b, 0);  /* latest state already acknowledged */
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) != 0x51);
    sheng_battmgr_timeout(&b); run_cycle(&b); run_cycle(&b);

    /* A timed-out write may have taken effect: reverting to the previous state still needs an explicit write. */
    sheng_battmgr_init(&b); sheng_battmgr_keyboard(&b, 0);
    CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
    run_cycle(&b); run_cycle(&b);
    sheng_battmgr_keyboard(&b, 1); CHECK(sheng_battmgr_next(&b, request) == 24);
    sheng_battmgr_keyboard(&b, 0); sheng_battmgr_timeout(&b);
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == 0x51 && !le32(request + 20));
    answer(request, reply); CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
    run_cycle(&b); run_cycle(&b);

    /* Timeout/error retries are bounded; reads continue and the periodic refresh retries later. */
    sheng_battmgr_init(&b); sheng_battmgr_keyboard(&b, 1);
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == 0x51);
        sheng_battmgr_timeout(&b);
    }
    CHECK(b.keyboard_tries == 3 && b.keyboard_result == -60);
    CHECK(run_cycle(&b) == BmFields && b.keyboard_acked == -1);
    keyboard_set_result = 1;
    sheng_battmgr_refresh(&b, 0);
    CHECK(run_cycle(&b) == BmFields - 7 + 3 && b.keyboard_tries == 3 && b.keyboard_result == 1);
    keyboard_set_result = 0;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b); run_cycle(&b);
    CHECK(b.keyboard_acked == 1 && b.keyboard_sets == 1);
    /* Reconnection creates a fresh queue and replays the last observed physical state. */
    sheng_battmgr_init(&b); sheng_battmgr_keyboard(&b, 1);
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == 0x51);
    answer(request, reply); CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
    run_cycle(&b); run_cycle(&b);

    /* Missing readings stay unknown; a transient failure preserves the last confirmed charger state. */
    sheng_battmgr_init(&b); sheng_battmgr_snapshot(&b, &s);
    CHECK(!s.external_known && !s.status_known && !s.charging);
    usb[0] = 1; usb[6] = 6; usb[7] = 6; battery[0] = 1;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s); CHECK(s.external_known && s.status_known && s.external && s.charging);
    failing_battery = 0; failing_usb = 0;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(!(b.valid & (1u << BmStatus)) && !(b.valid & (1u << BmUsbOnline)));
    CHECK(s.external_known && s.status_known && s.external && s.charging);
    failing_battery = failing_usb = 0xffffffffu;
    usb[0] = 0; battery[0] = 2;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s); CHECK(s.external_known && !s.external && !s.charging);
    usb[0] = 1; battery[0] = 1;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_refresh(&b, 0);
    CHECK(sheng_battmgr_next(&b, request) == 24); sheng_battmgr_timeout(&b);
    while (b.cursor != BmUsbOnline) {
        CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply);
        CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
    }
    CHECK(sheng_battmgr_next(&b, request) == 24); sheng_battmgr_timeout(&b); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s); CHECK(s.external && s.charging);

    /* A computer's standard port (SDP) at 100 mA: after the cycle the limit goes up to 900 mA, once; the next cycle reads it back. */
    sheng_battmgr_init(&b);
    usb[0] = 1; usb[6] = 1; usb[7] = 1; usb[5] = 100000; usb_set_count = 0; usb_set_result = 0;
    sheng_battmgr_refresh(&b, 1);
    CHECK(run_cycle(&b) == BmFields && b.limit_due == 900000);
    CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == SHENG_BATTMGR_OP_USB_SET && le32(request + 16) == 5);
    CHECK(le32(request + 20) == 900000 && sheng_battmgr_next(&b, reply) == 0);  /* one in flight */
    answer(request, reply);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer && b.limit_sets == 1 && !b.limit_result && b.cursor == 0);
    run_cycle(&b);
    CHECK(usb_set_count == 1 && b.value[BmUsbLimit] == 900000 && !b.limit_due);
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    CHECK(usb_set_count == 1);
    /* A firmware that keeps a lower limit (its own current limiting) is asked three times per port type, no more. */
    usb[5] = 500000; usb_set_result = 0;
    for (unsigned i = 0; i < 6; ++i) {
        sheng_battmgr_refresh(&b, 0);
        run_cycle(&b);
        usb[5] = 500000;
        if (b.limit_due) {CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply); usb[5] = 500000; sheng_battmgr_receive(&b, reply, 24);}
    }
    CHECK(usb_set_count == 3 && b.limit_tries == 3);
    /* A charging downstream port (CDP) asks for 1.5 A, tries counted afresh; a dedicated charger and an unset value ask for nothing. */
    usb[7] = 3; usb[6] = 3;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    CHECK(b.limit_due == 1500000 && b.limit_tries == 0);
    /* a refused set and a timed-out one count as tries */
    usb_set_result = 7;
    CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer && b.limit_result == 7 && b.limit_sets == 3);
    run_cycle(&b);
    CHECK(b.limit_due == 1500000 && sheng_battmgr_next(&b, request) == 24);
    sheng_battmgr_timeout(&b);
    CHECK(b.limit_result == -60 && !b.limit_in_flight && b.limit_tries == 2);
    CHECK(sheng_battmgr_receive(&b, reply, 24) == BmIgnored);  /* an answer to a set nobody waits for */
    usb[7] = 2; usb[6] = 2;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    CHECK(!b.limit_due);
    sheng_battmgr_init(&b);
    b.sdp_limit_ua = 0;
    usb[7] = 1; usb[6] = 1; usb[5] = 100000;
    sheng_battmgr_refresh(&b, 1);
    run_cycle(&b);
    CHECK(!b.limit_due && sheng_battmgr_next(&b, request) == 0);

    /* Stale/default BmPowerMax (33 W) on CDP or unverified DCP does not override measured V*I; verified PD uses BmPowerMax. */
    board_answers = 1;
    board[0x8a] = 3100000; board[0x8b] = 4600000; board[0xa6] = 3139000; board[0xa7] = 4487000;
    board[0x33] = 33; board[0x18] = 0; board[0x07] = 0;
    usb[0] = 1; usb[6] = 3; usb[7] = 3; usb[1] = 4572000; usb[4] = 900000; usb[3] = 900000;
    sheng_battmgr_init(&b);
    sheng_battmgr_refresh(&b, 1);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.raw_mah == 6239 && s.adapter_family == 0xe0004005u && s.adapter_watts == 4);
    usb[6] = 2; usb[7] = 2; usb[1] = 8824000; usb[4] = 3000000;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.adapter_family == 0xe0004004u && s.adapter_watts == 26);
    board[0x07] = 8; board[0x18] = 1; board[0x33] = 120;
    sheng_battmgr_refresh(&b, 0);
    run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.adapter_family == 0xe000400au && s.adapter_watts == 120);
    board_answers = 0;

    /* Plugging or unplugging external power, once a first reading is in, counts as a user action. An unknown reading (no answer
     * yet, or the channel restarted) changes nothing and is not compared. */
    {
        int last = -1;
        CHECK(sheng_battmgr_power_change(&last, 0, 1) == BmPowerSame && last == -1);
        CHECK(sheng_battmgr_power_change(&last, 1, 1) == BmPowerSame && last == 1);
        CHECK(sheng_battmgr_power_change(&last, 1, 1) == BmPowerSame && last == 1);
        CHECK(sheng_battmgr_power_change(&last, 1, 0) == BmPowerDisconnected && last == 0);
        CHECK(sheng_battmgr_power_change(&last, 0, 1) == BmPowerSame && last == 0);
        CHECK(sheng_battmgr_power_change(&last, 1, 0) == BmPowerSame && last == 0);
        CHECK(sheng_battmgr_power_change(&last, 1, 1) == BmPowerConnected && last == 1);
        last = -1;
        CHECK(sheng_battmgr_power_change(&last, 1, 0) == BmPowerSame && last == 0);
    }

    /* IOPMrootDomain AC sync must fire on the VERY FIRST known reading (including booting on battery!) once root exists. */
    {
        int root_ac = -1;
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 0, 0, 1) == 0 && root_ac == -1);
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 0, 0) == 0 && root_ac == -1);  /* root not up yet: retry later */
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 0, 1) == 1 && root_ac == 0);   /* first battery reading syncs false */
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 0, 1) == 0 && root_ac == 0);
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 1, 1) == 1 && root_ac == 1);   /* plug in syncs true */
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 1, 1) == 0 && root_ac == 1);
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 0, 0, 1) == 0 && root_ac == 1);   /* unknown preserves */
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 0, 1) == 1 && root_ac == 0);   /* unplug syncs false */
        root_ac = -1;
        CHECK(sheng_battmgr_root_ac_sync(&root_ac, 1, 1, 1) == 1 && root_ac == 1);   /* first AC reading syncs true */
    }

    /* WakeOnACChange gating: suppress requestUserActive when wake_on_ac==0 and panel_off==1. */
    CHECK(sheng_battmgr_should_request_user_active(BmPowerSame, 1, 0) == 0);
    CHECK(sheng_battmgr_should_request_user_active(BmPowerConnected, 1, 1) == 1);
    CHECK(sheng_battmgr_should_request_user_active(BmPowerDisconnected, 1, 1) == 1);
    CHECK(sheng_battmgr_should_request_user_active(BmPowerConnected, 0, 1) == 0);
    CHECK(sheng_battmgr_should_request_user_active(BmPowerDisconnected, 0, 1) == 0);
    CHECK(sheng_battmgr_should_request_user_active(BmPowerConnected, 0, 0) == 1);
    CHECK(sheng_battmgr_should_request_user_active(BmPowerDisconnected, 0, 0) == 1);

    /* AC dropout debounce: 0->1 immediate, PD renegotiation 1->0 blip filtered, sustained 1->0 confirms after 2x500ms, UCSI immediate. */
    {
        ShengAcDebounce d;
        int eff = -1;
        sheng_battmgr_ac_debounce_init(&d);
        /* Booting on battery takes effect immediately. */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 100, &eff) == BmAcDebounceStable && eff == 0);
        /* Plugging in (0 -> 1) takes effect immediately. */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 1, 0, 200, &eff) == BmAcDebounceStable && eff == 1);
        /* PD renegotiation blip: rapid 0 notifications over 300 ms must NOT flip AC off, and recovery cancels cleanly. */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 1000, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 0);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 1050, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 0);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 1200, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 0);
        CHECK(sheng_battmgr_ac_debounce(&d, 0, 0, 0, 1250, &eff) == BmAcDebouncePending && eff == 1);  /* unknown keeps pending */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 1, 0, 1300, &eff) == BmAcDebounceStable && eff == 1 && !d.drop_pending);
        /* Recovery after 1 confirmation still cancels pending drop. */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 2000, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 0);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 2500, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 1);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 1, 0, 2700, &eff) == BmAcDebounceStable && eff == 1 && !d.drop_pending);
        /* Sustained 1 -> 0 without UCSI flips after 2 spaced confirmations (~1000 ms). */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 3000, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 0);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 3500, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 1);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 3600, &eff) == BmAcDebouncePending && eff == 1 && d.confirms == 1);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 0, 4000, &eff) == BmAcDebounceStable && eff == 0 && !d.drop_pending);
        /* Explicit UCSI disconnect bypasses debounce immediately. */
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 1, 0, 5000, &eff) == BmAcDebounceStable && eff == 1);
        CHECK(sheng_battmgr_ac_debounce(&d, 1, 0, 1, 5010, &eff) == BmAcDebounceStable && eff == 0 && !d.drop_pending);
    }

    /* Weak 500 mA SDP net-discharge sets charging=0 while preserving external=1; PD and net-charging SDP keep charging=1. */
    board_answers = 0;
    usb_set_result = 0;
    sheng_battmgr_init(&b);
    battery[0] = 1; battery[1] = 1; battery[2] = 1; battery[4] = 5000; battery[5] = 95;
    usb[0] = 1; usb[5] = 900000; usb[6] = 1; usb[7] = 1;
    battery[9] = 250000;  /* discharge-positive -> current_ma = -250 < -50 */
    sheng_battmgr_refresh(&b, 1); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.external && !s.charging && s.current_ma == -250);
    battery[9] = 40000;   /* current_ma = -40 >= -50: still counts as charging */
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.external && s.charging && s.current_ma == -40);
    battery[9] = -300000; /* net charging +300 mA */
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.external && s.charging && s.current_ma == 300);
    usb[6] = 1; usb[7] = 6; battery[9] = 250000;  /* PD charger with momentary -250 mA spike stays charging */
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.external && s.charging);

    /* AtWarnLevel (<= 10 % on battery only) and BatteryHealth / SOH / MaximumCapacityPercent mapping. */
    usb[0] = 0; battery[0] = 2; battery[2] = 1; battery[4] = 1100;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 11 && !s.warn && !s.critical);
    battery[4] = 1000;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 10 && s.warn && !s.critical);
    battery[4] = 200;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.percent == 2 && s.warn && s.critical);
    usb[0] = 1; battery[0] = 1; battery[9] = -500000;
    sheng_battmgr_refresh(&b, 0); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(!s.warn && !s.critical);
    /* SOH clamping (104 -> 100), fallback when BmSoh invalid, degraded < 80 %, and bad BmHealth codes. */
    battery[1] = 11; battery[5] = 104; battery[18] = 8600000; battery[17] = 8800000;  /* WARM + >100 SOH */
    sheng_battmgr_refresh(&b, 1); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.soh == 100 && s.max_capacity_percent == 100 && s.health_good);
    battery[1] = 0; battery[5] = 0;  /* unknown health + invalid SOH -> fallback full/design = 98% */
    sheng_battmgr_refresh(&b, 1); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.soh == 0 && s.max_capacity_percent == 98 && s.health_good);
    battery[1] = 1; battery[5] = 76;  /* degraded SOH < 80% -> Check Battery */
    sheng_battmgr_refresh(&b, 1); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.soh == 76 && s.max_capacity_percent == 76 && !s.health_good);
    battery[1] = 3; battery[5] = 95;  /* POWER_SUPPLY_HEALTH_DEAD -> Check Battery even with good SOH */
    sheng_battmgr_refresh(&b, 1); run_cycle(&b);
    sheng_battmgr_snapshot(&b, &s);
    CHECK(s.health == 3 && !s.health_good);
    battery[1] = 1; battery[5] = 96;

    /* Opt-in 80 % hysteresis charge limit (OP_BOARD_SET 0x2a / BmInputSuspend): default off, suspend/hysteresis/resume,
     * unplug-clear, disable-clear, mid-cycle write after BmInputSuspend, write error/timeout/readback-mismatch auto-fallback. */
    {
        board_answers = 1;
        board[0x8a] = 0; board[0x8b] = 0; board[0xa6] = 0; board[0xa7] = 0;
        board[SHENG_BATTMGR_INPUT_SUSPEND] = 0;
        suspend_set_count = 0; suspend_set_value = 99; suspend_set_result = 0; suspend_apply_to_board = 1;
        usb[0] = 1; usb[6] = 6; usb[7] = 6; battery[0] = 1; battery[4] = 9500;
        sheng_battmgr_init(&b);
        /* Default limit == 0 never touches BmInputSuspend even at 95 %. */
        sheng_battmgr_refresh(&b, 1); run_cycle(&b);
        CHECK(suspend_set_count == 0 && !b.charge_suspended_by_us && !b.charge_limit_faulted);
        /* Out-of-range limits (59, 96) are rejected to disabled (0). */
        sheng_battmgr_set_charge_limit(&b, 59);
        CHECK(b.charge_limit_pct == 0);
        sheng_battmgr_set_charge_limit(&b, 96);
        CHECK(b.charge_limit_pct == 0);
        /* Enable 80 % below threshold (75 %): no write. */
        battery[4] = 7500;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        sheng_battmgr_set_charge_limit(&b, 80);
        CHECK(b.charge_limit_pct == 80 && sheng_battmgr_next(&b, request) == 0 && suspend_set_count == 0);
        /* Reach 80 %: queues OP_BOARD_SET 0x2a = 1, acks, read-back cycle verifies BmInputSuspend == 1. */
        battery[4] = 8000;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(b.suspend_wanted == 1);
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == SHENG_BATTMGR_OP_BOARD_SET &&
              le32(request + 16) == SHENG_BATTMGR_INPUT_SUSPEND && le32(request + 20) == 1);
        answer(request, reply);
        CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer && b.suspend_acked == 1 && b.suspend_verify_pending == 1);
        run_cycle(&b);  /* read-back verification cycle */
        CHECK(suspend_set_count == 1 && board[SHENG_BATTMGR_INPUT_SUSPEND] == 1 && b.charge_suspended_by_us == 1 &&
              b.suspend_wanted == -1 && !b.charge_limit_faulted);
        /* Hysteresis deadband (79 %): stays suspended with zero writes. */
        battery[4] = 7900;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(sheng_battmgr_next(&b, request) == 0 && b.charge_suspended_by_us == 1 && suspend_set_count == 1);
        /* Drop to 78 % (limit - 2): resumes charging via OP_BOARD_SET 0x2a = 0 and verifies read-back == 0. */
        battery[4] = 7800;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(b.suspend_wanted == 0);
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 16) == SHENG_BATTMGR_INPUT_SUSPEND && le32(request + 20) == 0);
        answer(request, reply);
        CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
        run_cycle(&b);
        CHECK(suspend_set_count == 2 && board[SHENG_BATTMGR_INPUT_SUSPEND] == 0 && b.charge_suspended_by_us == 0 &&
              b.suspend_wanted == -1);
        /* Re-suspend at 82 %, then unplug: must immediately clear BmInputSuspend = 0! */
        battery[4] = 8200;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
        run_cycle(&b);
        CHECK(b.charge_suspended_by_us == 1 && board[SHENG_BATTMGR_INPUT_SUSPEND] == 1);
        usb[0] = 0; battery[0] = 2;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(b.suspend_wanted == 0);
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 0);
        answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
        run_cycle(&b);
        CHECK(b.charge_suspended_by_us == 0 && board[SHENG_BATTMGR_INPUT_SUSPEND] == 0 && b.suspend_wanted == -1);
        /* Mid-cycle disable AFTER BmInputSuspend was already read as 1: must wait for fresh read-back without false fault. */
        usb[0] = 1; battery[0] = 1; battery[4] = 8500;
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
        run_cycle(&b);
        CHECK(b.charge_suspended_by_us == 1 && board[SHENG_BATTMGR_INPUT_SUSPEND] == 1);
        sheng_battmgr_refresh(&b, 1);  /* slow cycle includes BmHealth/BmSoh AFTER BmInputSuspend */
        while (b.cursor <= BmInputSuspend) {
            CHECK(sheng_battmgr_next(&b, request) == 24); answer(request, reply);
            CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
        }
        CHECK(b.cursor == BmHealth && b.value[BmInputSuspend] == 1);
        sheng_battmgr_set_charge_limit(&b, 0);  /* disable mid-cycle after BmInputSuspend */
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 8) == SHENG_BATTMGR_OP_BOARD_SET &&
              le32(request + 16) == SHENG_BATTMGR_INPUT_SUSPEND && le32(request + 20) == 0);
        answer(request, reply);
        CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer && b.suspend_verify_pending == 2);
        run_cycle(&b);  /* finishes BmHealth/BmSoh of old cycle -> decrements suspend_verify_pending to 1, starts fresh cycle */
        CHECK(!b.charge_limit_faulted && b.suspend_verify_pending == 1);
        run_cycle(&b);  /* fresh cycle reads BmInputSuspend == 0 and confirms */
        CHECK(!b.charge_limit_faulted && b.charge_suspended_by_us == 0 && b.suspend_wanted == -1);
        /* Firmware error on suspend=1: bounded 3 retries, then auto-fallback clears 0 and faults until reconfigured. */
        suspend_set_count = 0; suspend_set_result = 5;
        sheng_battmgr_set_charge_limit(&b, 80);
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 1);
            answer(request, reply);
            CHECK(sheng_battmgr_receive(&b, reply, 24) == BmAnswer);
        }
        CHECK(suspend_set_count == 3 && b.charge_limit_faulted == 1 && b.suspend_wanted == 0);
        suspend_set_result = 0;  /* fallback write 0 succeeds */
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 0);
        answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
        run_cycle(&b);
        CHECK(b.charge_limit_faulted == 1 && b.charge_suspended_by_us == 0 && board[SHENG_BATTMGR_INPUT_SUSPEND] == 0);
        sheng_battmgr_refresh(&b, 0); run_cycle(&b);
        CHECK(sheng_battmgr_next(&b, request) == 0);  /* stays faulted, does not retry */
        /* Timeout on suspend=1: bounded 3 retries, then auto-fallback explicitly writes 0 so charging cannot wedge off. */
        board[SHENG_BATTMGR_INPUT_SUSPEND] = 1;  /* simulate firmware silently applying 1 before timeout */
        sheng_battmgr_set_charge_limit(&b, 0);
        sheng_battmgr_set_charge_limit(&b, 80);
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 1);
            sheng_battmgr_timeout(&b);
        }
        CHECK(b.suspend_result == -60 && b.charge_limit_faulted == 1 && b.suspend_wanted == 0);
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 0);
        answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
        run_cycle(&b);
        CHECK(board[SHENG_BATTMGR_INPUT_SUSPEND] == 0 && b.charge_suspended_by_us == 0 && b.charge_limit_faulted == 1);
        /* Read-back mismatch (firmware acks 1 but BmInputSuspend stays 0): bounded 3 retries -> auto-fallback to 0. */
        suspend_apply_to_board = 0; board[SHENG_BATTMGR_INPUT_SUSPEND] = 0;
        sheng_battmgr_set_charge_limit(&b, 0);
        sheng_battmgr_set_charge_limit(&b, 80);
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 1);
            answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
            run_cycle(&b);
        }
        CHECK(b.suspend_result == -5 && b.charge_limit_faulted == 1 && b.suspend_wanted == 0);
        CHECK(sheng_battmgr_next(&b, request) == 24 && le32(request + 20) == 0);
        answer(request, reply); sheng_battmgr_receive(&b, reply, 24);
        run_cycle(&b);
        CHECK(b.charge_suspended_by_us == 0 && b.charge_limit_faulted == 1 && sheng_battmgr_next(&b, request) == 0);
        suspend_apply_to_board = 1;
        board_answers = 0;
    }

    printf("PASS battery manager: %u checks\n", checks);
    return 0;
}
