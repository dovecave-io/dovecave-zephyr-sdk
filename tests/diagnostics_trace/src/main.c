/*
 * Crash reports on a Cortex-M33 in QEMU. The program crashes once per start, each time in another
 * way, and prints the report of the crash before. The flash is empty after each start, so every
 * report has a credit. run.py compares the reports with the functions below.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/printk.h>

#include <courier/client.h>
#include <courier/courier_rs.h>
#include <dovecave/diagnostics.h>

#include "../../../src/diagnostics.h"
#include <courier/extension.h>
#include "fake_hci.h"

LOG_MODULE_REGISTER(trace_test, LOG_LEVEL_DBG);

/* Public test vector: CRED_R of RFC 9529, Section 3. */
static const uint8_t cred_r[] = {
	0xa2, 0x02, 0x6b, 0x65, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x2e, 0x65, 0x64, 0x75, 0x08,
	0xa1, 0x01, 0xa5, 0x01, 0x02, 0x02, 0x41, 0x32, 0x20, 0x01, 0x21, 0x58, 0x20, 0xbb, 0xc3,
	0x49, 0x60, 0x52, 0x6e, 0xa4, 0xd3, 0x2e, 0x94, 0x0c, 0xad, 0x2a, 0x23, 0x41, 0x48, 0xdd,
	0xc2, 0x17, 0x91, 0xa1, 0x2a, 0xfb, 0xcb, 0xac, 0x93, 0x62, 0x20, 0x46, 0xdd, 0x44, 0xf0,
	0x22, 0x58, 0x20, 0x45, 0x19, 0xe2, 0x57, 0x23, 0x6b, 0x2a, 0x0c, 0xe2, 0x02, 0x3f, 0x09,
	0x31, 0xf1, 0xf3, 0x86, 0xca, 0x7a, 0xfd, 0xa6, 0x4f, 0xcd, 0xe0, 0x10, 0x8c, 0x22, 0x4c,
	0x51, 0xea, 0xbf, 0x60, 0x72,
};

/* RAM that a start does not change. */
#define MARK 0x5ca1ab1eU
static __noinit uint32_t mark;
static __noinit uint32_t step;
/* Written by QEMU at each reset: the address of core::panicking::panic. See run.py. */
__noinit uint32_t rust_panic_address;

static volatile int counter;
/* The compiler does not know the value. Otherwise it finds out that some calls do not return. */
static volatile int one = 1;
static bool walk_fault;

void __real_diag_stack_walk(const struct diag_walk_start *from, diag_walk_cb cb, void *cookie);
void __wrap_diag_stack_walk(const struct diag_walk_start *from, diag_walk_cb cb, void *cookie)
{
	if (walk_fault) {
		__asm__ volatile("udf #1");
	}
	__real_diag_stack_walk(from, cb, cookie);
}

/* No server exists here. The send function returns an error after the complete way to the Courier
 * thread and back.
 */
enum courier_client_state __wrap_courier_client_state(void)
{
	return COURIER_CLIENT_READY;
}

/* Each function changes `counter` after its call, so that the compiler makes no tail call. */
static __noinline int read_register(int n)
{
	if (n > 0) {
		__asm__ volatile("udf #0");
	}
	return n + counter;
}
static __noinline void read_channel(int n)
{
	counter = read_register(n) + 1;
}
static __noinline void read_all(int n)
{
	read_channel(n);
	counter++;
}
static __noinline void check_range(int n)
{
	__ASSERT(n == 0, "value %d", n);
	counter++;
}
static __noinline void open_valve(int n)
{
	check_range(n);
	counter++;
}
static __noinline void give_up(int n)
{
	if (n > 0) {
		k_oops();
	}
	counter++;
}
static __noinline void check_state(int n)
{
	give_up(n);
	counter++;
}
/* k_oops() is the last instruction: the return address is in the next function. */
static __noinline void give_up_at_end(void)
{
	k_oops();
	CODE_UNREACHABLE;
}
static __noinline void check_state_at_end(void)
{
	give_up_at_end();
	counter++;
}
static __noinline int parse_large(int n)
{
	volatile char line[400];

	line[n % 400] = (char)n;
	return parse_large(n + 1) + line[3];
}
/* The compiler uses another instruction for a frame above 508 bytes. */
static __noinline int parse_wide(int n)
{
	volatile char line[600];

	line[n % 600] = (char)n;
	return parse_wide(n + 1) + line[3];
}
static __noinline int parse_small(int n)
{
	return n > 0 ? parse_small(n + counter + 1) + counter : 0;
}
static __noinline void format_page(int n)
{
	volatile char page[2000];

	page[n] = (char)n;
	read_all(n);
	counter += page[n + 1];
}
static __noinline void call_handler(int n)
{
	void (*volatile handler)(int) = NULL;

	handler(n);
	counter++;
}
/* Functions with keys use LR as a data register. 0x5ec2e75a stands for a part of a key. */
static __noinline void multiply(int n)
{
	__asm__ volatile("mov lr, %0\nudf #2" : : "r"(n * 0x5ec2e75a) : "lr");
	counter++;
}
static __noinline void encrypt(int n)
{
	multiply(n);
	counter++;
}
static __noinline void write_value(int *target)
{
	*target = 1;
	counter++;
}

static void undefined_expiry(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	read_all(one);
	counter++;
}
static void oops_expiry(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	check_state(one);
	counter++;
}
static K_TIMER_DEFINE(undefined_timer, undefined_expiry, NULL);
static K_TIMER_DEFINE(oops_timer, oops_expiry, NULL);

static bool connect_crash, state_crash;

static void on_connected(struct bt_conn *conn, uint8_t err)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(err);
	if (connect_crash) {
		read_all(one);
		counter++;
	}
}
BT_CONN_CB_DEFINE(callbacks) = {.connected = on_connected};

static void on_state(enum courier_client_state state, void *user_data)
{
	ARG_UNUSED(user_data);
	if (state_crash && state != COURIER_CLIENT_UNPROVISIONED) {
		read_all(one);
		/* Another value than above. The compiler joins functions with the same code. */
		counter += 2;
	}
}
COURIER_STATE_OBSERVER_DEFINE(state_observer, on_state, NULL);

static int rust_panic(void *arg)
{
	void (*panic)(const char *text, size_t len, const void *location) = arg;

	panic("test", 4, NULL);
	return counter++;
}

enum {
	UNDEFINED,
	ASSERTION,
	OOPS,
	OOPS_AT_END,
	OVERFLOW_LARGE,
	OVERFLOW_WIDE,
	OVERFLOW_SMALL,
	LARGE_FRAME,
	NULL_CALL,
	BAD_WRITE,
	INTERRUPT_UNDEFINED,
	INTERRUPT_OOPS,
	RUST_PANIC,
	COURIER_THREAD,
	BLUETOOTH_RX,
	DATA_IN_LR,
	WALK_FAULT,
	STEPS,
};
static const char *const names[] = {
	"undefined", "assertion", "oops", "oops-at-end", "overflow-large", "overflow-wide",
	"overflow-small", "large-frame", "null-call", "bad-write",
	"interrupt-undefined", "interrupt-oops", "rust-panic",
	"courier-thread", "bluetooth-rx", "data-in-lr", "walk-fault",
};
BUILD_ASSERT(ARRAY_SIZE(names) == STEPS);

static void provision(void)
{
	int r = courier_identity_create("trace", NULL);

	if (r == 0) {
		r = courier_bind("example.edu", cred_r, sizeof(cred_r));
	}
	printk("@provision %d\n", r);
}

static void victim(void *a, void *b, void *c)
{
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	switch ((int)(intptr_t)a) {
	case UNDEFINED:
		read_all(one);
		break;
	case ASSERTION:
		open_valve(one);
		break;
	case OOPS:
		check_state(one);
		break;
	case OOPS_AT_END:
		check_state_at_end();
		break;
	case OVERFLOW_LARGE:
		parse_large(one);
		break;
	case OVERFLOW_WIDE:
		parse_wide(one);
		break;
	case OVERFLOW_SMALL:
		parse_small(one);
		break;
	case LARGE_FRAME:
		format_page(one);
		break;
	case NULL_CALL:
		call_handler(one);
		break;
	case BAD_WRITE:
		/* The code. The MPU does not permit the access. */
		write_value((int *)(uintptr_t)DT_REG_ADDR(DT_CHOSEN(zephyr_flash)));
		break;
	case DATA_IN_LR:
		encrypt(one);
		break;
	case INTERRUPT_UNDEFINED:
	case INTERRUPT_OOPS:
		k_timer_start((int)(intptr_t)a == INTERRUPT_OOPS ? &oops_timer : &undefined_timer,
			      K_MSEC(5), K_NO_WAIT);
		for (;;) {
			/* The interrupt finds a stack pointer that is no multiple of 8. */
			__asm__ volatile("sub sp, #4\nnop\nnop\nnop\nnop\nadd sp, #4");
		}
	case RUST_PANIC:
		(void)courier_extension_call(rust_panic, (void *)rust_panic_address);
		break;
	case COURIER_THREAD:
		state_crash = true;
		provision();
		break;
	case BLUETOOTH_RX:
		connect_crash = true;
		provision();
		k_sleep(K_SECONDS(1));
		fake_hci_connect();
		k_sleep(K_SECONDS(1));
		break;
	default:
		walk_fault = true;
		read_all(one);
		break;
	}
	counter++;
	k_sleep(K_SECONDS(2));
	printk("@no-crash\n");
}

static void print_record(const char *word, uint16_t id)
{
	static uint8_t data[COURIER_DATA_MAX];
	int r = -ENOENT;

	for (int i = 0; i < 100 && r == -ENOENT; i++) {
		r = courier_data_load(id, data, sizeof(data));
		k_sleep(K_MSEC(20));
	}
	/* The logging thread has lower priority and writes to the same console. */
	k_sleep(K_MSEC(100));
	printk("@%s ", word);
	for (int i = 0; i < r; i++) {
		printk("%02x", data[i]);
	}
	printk("\n");
}

static void print_stack(const struct k_thread *thread, void *user_data)
{
	size_t unused = 0;

	ARG_UNUSED(user_data);
	if (k_thread_stack_space_get(thread, &unused) == 0) {
		printk("@stack %s %u of %u\n", k_thread_name_get((k_tid_t)thread),
		       (unsigned int)(thread->stack_info.size - unused),
		       (unsigned int)thread->stack_info.size);
	}
}

int main(void)
{
	static K_THREAD_STACK_DEFINE(stack, 4096);
	static struct k_thread thread;
	static const uint8_t secret[] = {0xde, 0xad, 0xbe, 0xef};
	int r = courier_client_start(NULL);

	if (r != 0) {
		printk("@start %d\n", r);
		return 0;
	}
	if (mark != MARK) {
		mark = MARK;
		step = 0;
	} else {
		printk("@crash %s\n", names[step]);
		print_record("report", CONFIG_DOVECAVE_DIAGNOSTICS_DATA_ID + 1);
		print_record("log", CONFIG_DOVECAVE_DIAGNOSTICS_DATA_ID + 2);
		k_thread_foreach(print_stack, NULL);
		step++;
	}
	if (step >= STEPS) {
		printk("@end\n");
		return 0;
	}
	k_thread_create(&thread, stack, K_THREAD_STACK_SIZEOF(stack), victim,
			(void *)(intptr_t)step, NULL, NULL, 5, 0, K_FOREVER);
	k_thread_name_set(&thread, "victim");
	/* Without a pause: these messages wait in the buffer of the logging at the crash. */
	LOG_INF("not recorded");
	LOG_HEXDUMP_ERR(secret, sizeof(secret), "data");
	LOG_WRN("before %s", names[step]);
	k_thread_start(&thread);
	return 0;
}
