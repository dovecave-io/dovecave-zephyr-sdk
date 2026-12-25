/*
 * Dovecave diagnostics: the crash record in the RAM region that survives a software reset.
 *
 * The capture runs in the fatal error handler. The kernel, Bluetooth and Courier can be in any
 * state, so it writes to the region only. The one kernel function is k_uptime_get(). The kernel
 * itself used it just before, for the time of its log message.
 *
 * A device never records memory: the RAM can contain keys. The registers r0 to r12 are left out for
 * the same reason. LR is recorded only if it has an address of the code.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/linker-defs.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/reboot.h>

#include <courier/extension.h>
#include <dovecave/diagnostics.h>

#include "diagnostics.h"

/* Change it with every change of struct diag_region: after an update another image wrote it. */
#define MAGIC 0x43444731U
#define VALID 0x56414c44U

#if !DT_HAS_CHOSEN(dovecave_diagnostics)
#error "Diagnostics need the chosen node dovecave,diagnostics, see docs/diagnostics.md"
#endif
#define REGION_NODE DT_CHOSEN(dovecave_diagnostics)
#define REGION_SIZE DT_REG_SIZE(REGION_NODE)

#ifdef CONFIG_DOVECAVE_DIAGNOSTICS_LOG
#define LOG_SIZE CONFIG_DOVECAVE_DIAGNOSTICS_LOG_SIZE
#else
#define LOG_SIZE 0
#endif
BUILD_ASSERT(REGION_SIZE >= DIAG_HEAD + LOG_SIZE,
	     "The region dovecave,diagnostics needs 512 bytes plus CONFIG_DOVECAVE_DIAGNOSTICS_LOG_SIZE");
BUILD_ASSERT(sizeof(struct diag_region) == DIAG_HEAD);
BUILD_ASSERT(sizeof(CONFIG_DOVECAVE_DIAGNOSTICS_VERSION) > 1 &&
		     sizeof(CONFIG_DOVECAVE_DIAGNOSTICS_VERSION) <= DIAG_VERSION_MAX + 1,
	     "Add a file VERSION to the application, or set CONFIG_DOVECAVE_DIAGNOSTICS_VERSION to 1 to "
	     "40 characters");
#ifdef CONFIG_ARM
BUILD_ASSERT(!IS_ENABLED(CONFIG_SIMPLIFIED_EXCEPTION_CODES),
	     "The diagnostics need CONFIG_SIMPLIFIED_EXCEPTION_CODES=n: it removes the reason");
#endif

static struct diag_image running;
static enum diag_kind pending;
static bool image_unknown;
/* Before the stored switch is known, the device records. */
static bool recording = true;
/* State of the capture in this start. */
static enum { IDLE, CAPTURING, CAPTURED } capture;
static bool has_code;
static uint32_t code;

/* --- Region -------------------------------------------------------------------------------- */

#ifdef CONFIG_ARCH_POSIX
/* native_sim: a partition of the flash simulator, addressed as memory. The simulator maps its file.
 * A write is therefore in the file at once and survives the end of the process.
 */
#include <zephyr/drivers/flash/flash_simulator.h>
#include <zephyr/storage/flash_map.h>

#include "cmdline.h"
#include "posix_native_task.h"

static struct diag_region *region;

static void region_find(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_MTD_FROM_PARTITION(REGION_NODE));
	size_t size;
	uint8_t *memory = flash_simulator_get_memory(dev, &size);

	if (memory != NULL && DT_REG_ADDR(REGION_NODE) + REGION_SIZE <= size) {
		region = (struct diag_region *)(memory + DT_REG_ADDR(REGION_NODE));
	}
}

struct diag_region *diag_region_get(void)
{
	return region;
}

static char *sim_cause;

static void add_options(void)
{
	static struct args_struct_t options[] = {
		{.option = "reset_cause",
		 .name = "watchdog|lockup",
		 .type = 's',
		 .dest = &sim_cause,
		 .descript = "Reset cause for the Dovecave diagnostics. The simulator has no watchdog"},
		ARG_TABLE_ENDMARKER,
	};

	native_add_command_line_opts(options);
}
NATIVE_TASK(add_options, PRE_BOOT_1, 1);

static uint32_t reset_cause(void)
{
	if (sim_cause != NULL && strcmp(sim_cause, "watchdog") == 0) {
		return RESET_WATCHDOG;
	}
	return sim_cause != NULL && strcmp(sim_cause, "lockup") == 0 ? RESET_CPU_LOCKUP : 0;
}
#else
struct diag_region *diag_region_get(void)
{
	return (struct diag_region *)DT_REG_ADDR(REGION_NODE);
}

static void region_find(void)
{
}

static uint32_t reset_cause(void)
{
	uint32_t cause = 0;

	return hwinfo_get_reset_cause(&cause) == 0 ? cause : 0;
}
#endif

void diag_region_sync(void)
{
	(void)sys_cache_data_flush_range(diag_region_get(), REGION_SIZE);
}

/* After a loss of power the RAM has random content. */
static bool region_ok(const struct diag_region *r)
{
	return r->magic == MAGIC && r->missed_check == ~r->missed;
}

static void region_reset(struct diag_region *r)
{
	memset(r->head, 0, sizeof(r->head));
	r->missed_check = ~r->missed;
	r->magic = MAGIC;
}

static uint32_t crash_crc(const struct diag_region *r)
{
	return crc32_ieee((const uint8_t *)&r->crash, sizeof(r->crash));
}

static uint32_t trace_crc(const struct diag_region *r)
{
	return crc32_ieee((const uint8_t *)&r->trace, sizeof(r->trace));
}

uint32_t diag_missed(void)
{
	const struct diag_region *r = diag_region_get();

	return r == NULL ? 0 : r->missed;
}

void diag_missed_set(uint32_t n)
{
	struct diag_region *r = diag_region_get();

	if (r != NULL) {
		r->missed = n;
		r->missed_check = ~n;
	}
}

/* --- Build ID and version ------------------------------------------------------------------ */

const struct diag_image *diag_image_running(void)
{
	return &running;
}

static void image_read(void)
{
	strncpy(running.version, CONFIG_DOVECAVE_DIAGNOSTICS_VERSION, DIAG_VERSION_MAX);
	for (char *c = running.version; *c != '\0'; c++) {
		*c = diag_printable(*c);
	}
#ifdef CONFIG_ARCH_POSIX
	/* The ELF file of native_sim is a program of the host. Its addresses change with each start. */
	running.build_id_len = hex2bin(CONFIG_DOVECAVE_DIAGNOSTICS_SIM_BUILD_ID,
				       strlen(CONFIG_DOVECAVE_DIAGNOSTICS_SIM_BUILD_ID),
				       running.build_id, sizeof(running.build_id));
	if (running.build_id_len < DIAG_BUILD_ID_MIN) {
		running.build_id_len = DIAG_BUILD_ID_MIN;
	}
#else
	/* The note of the linker: sizes of name and content, type, "GNU", content. */
	extern const uint8_t dovecave_build_id_note[];
	uint32_t len = sys_get_le32(&dovecave_build_id_note[4]);

	running.build_id_len = (uint8_t)MIN(len, sizeof(running.build_id));
	memcpy(running.build_id, &dovecave_build_id_note[16], running.build_id_len);
#endif
}

/* --- Capture ------------------------------------------------------------------------------- */

#ifdef CONFIG_ARM

/* svc #2: k_panic(), k_oops() and failed assertions. */
#define SVC_FATAL     0xdf02U
#define XPSR_REALIGN  BIT(9)
/* EXC_RETURN: the frame is on the process stack; the exception came from a thread; the frame has no
 * registers of the FPU.
 */
#define RETURN_PSP    BIT(2)
#define RETURN_THREAD BIT(3)
#define RETURN_BASIC  BIT(4)
#define FPU_FRAME     72U
/* z_thread_entry() is the end of every thread. It is shorter than this. */
#define THREAD_ENTRY_MAX 128U

static bool in_code(uint32_t a)
{
	return a >= (uint32_t)__text_region_start && a < (uint32_t)__text_region_end;
}

/* LR has a return address, or the value of an exception entry (EXC_RETURN). Many functions use it as
 * a data register in between, also the ones with keys.
 */
static bool is_return(uint32_t lr)
{
	return in_code(lr) || lr >= 0xffffff00U;
}

struct walk {
	struct diag_trace *trace;
	/* The walk is at the start of the thread. */
	bool at_end;
	/* The next addresses are wrong or have no place. */
	bool stopped;
};

static bool on_address(void *cookie, uint32_t value)
{
	extern void z_thread_entry(k_thread_entry_t entry, void *p1, void *p2, void *p3);
	struct walk *w = cookie;
	struct diag_trace *t = w->trace;
	uint32_t a = value & ~1U;

	if (!in_code(a)) {
		return false;
	}
	if (t->count == DIAG_TRACE_MAX) {
		w->stopped = true;
		return false;
	}
	t->address[t->count++] = a;
	if (a - ((uint32_t)z_thread_entry & ~1U) <= THREAD_ENTRY_MAX) {
		w->at_end = true;
		return false;
	}
	return true;
}

static bool in_ram(uint32_t a, size_t len)
{
	uint32_t start = DT_REG_ADDR(DT_CHOSEN(zephyr_sram));
	uint32_t size = DT_REG_SIZE(DT_CHOSEN(zephyr_sram));

	return (a & 3U) == 0 && a >= start && a - start <= size - len;
}

/* Zephyr before 4.4 leaves exc_return at 0 after k_panic(), k_oops() and a failed assertion. The entry
 * of the exception stored the value behind the callee registers and the address of the frame.
 */
static uint32_t exception_return(const struct arch_esf *esf)
{
	const uint32_t *callee = (const uint32_t *)esf->extra_info.callee;

	if (esf->extra_info.exc_return != 0 || callee == NULL) {
		return esf->extra_info.exc_return;
	}
	return callee[ROUND_UP(sizeof(_callee_saved_t), 8) / sizeof(uint32_t) + 1];
}

/* Address of the exception frame, or 0. Both exception entries of Zephyr store it behind the callee
 * registers. extra_info.msp is 0 after a kernel panic at the pinned revision.
 */
static uint32_t frame_address(const struct arch_esf *esf)
{
	const uint32_t *callee = (const uint32_t *)esf->extra_info.callee;
	uint32_t frame;

	if (callee == NULL) {
		return 0;
	}
	frame = (exception_return(esf) & RETURN_PSP) != 0
			? esf->extra_info.callee->psp
			: callee[ROUND_UP(sizeof(_callee_saved_t), 8) / sizeof(uint32_t)];
	return in_ram(frame, sizeof(esf->basic)) ? frame : 0;
}

/* After some stack overflows the CPU has no place for the exception frame. It then writes none,
 * and the frame has old stack content instead of the registers.
 */
static bool frame_written(unsigned int reason, uint32_t frame)
{
	if (reason == K_ERR_ARM_MEM_STACKING || reason == K_ERR_ARM_BUS_STACKING) {
		return false;
	}
#ifdef CONFIG_THREAD_STACK_INFO
	if (reason == K_ERR_STACK_CHK_FAIL && _current != NULL) {
		return frame > _current->stack_info.start;
	}
#endif
	return true;
}

/* Stack pointer before the exception. */
static uint32_t stack_pointer(const struct arch_esf *esf, uint32_t frame)
{
	return frame + sizeof(esf->basic) +
	       ((exception_return(esf) & RETURN_BASIC) == 0 ? FPU_FRAME : 0) +
	       ((esf->basic.xpsr & XPSR_REALIGN) != 0 ? sizeof(uint32_t) : 0);
}

/* Operand of "sub sp, #n", 0 for another instruction. A stack overflow stops this instruction at
 * the start of a function. The unwind table describes the stack after it.
 */
static uint32_t missing_frame(uint32_t pc)
{
	const uint16_t *op = (const uint16_t *)pc;
	uint32_t imm;

	if ((op[0] & 0xff80U) == 0xb080U) {
		return (op[0] & 0x7fU) * 4U;
	}
	if ((op[0] & 0xfbffU) != 0xf1adU && (op[0] & 0xfbffU) != 0xf2adU) {
		return 0;
	}
	if ((op[1] & 0x8f00U) != 0x0d00U) {
		return 0;
	}
	imm = ((op[0] & 0x400U) << 1) | ((op[1] & 0x7000U) >> 4) | (op[1] & 0xffU);
	if ((op[0] & 0x200U) != 0 || imm < 0x100U) {
		return imm;
	}
	/* Modified constant: eight bits with a rotation. The other forms are no stack size. */
	return imm < 0x400U ? 0 : (0x80U | (imm & 0x7fU)) << (32U - (imm >> 7));
}

/* Registers and flags of the record. Returns the address of the frame, or 0. */
static uint32_t capture_registers(struct diag_crash *c, unsigned int reason,
				  const struct arch_esf *esf)
{
	uint32_t frame;

	if (esf == NULL) {
		c->flags |= k_is_in_isr() ? DIAG_FLAG_INTERRUPT : 0;
		return 0;
	}
	if ((exception_return(esf) & RETURN_THREAD) == 0) {
		c->flags |= DIAG_FLAG_INTERRUPT;
	}
	frame = frame_address(esf);
	if (frame == 0 || !frame_written(reason, frame)) {
		return 0;
	}
	c->registers[0] = esf->basic.pc;
	if (is_return(esf->basic.lr)) {
		c->registers[1] = esf->basic.lr;
	} else {
		c->flags |= DIAG_FLAG_NO_LR;
	}
	c->registers[2] = stack_pointer(esf, frame);
	c->registers[3] = esf->basic.xpsr;
	c->present |= BIT(DIAG_KEY_REGISTERS);
	return frame;
}

/* Writes the trace. Returns false if it is not complete. */
static bool capture_trace(struct diag_trace *t, unsigned int reason, const struct arch_esf *esf,
			  uint32_t frame)
{
	struct walk w = {.trace = t};
	struct diag_walk_start from = {0};
	const _callee_saved_t *callee;
	uint32_t pc;
	uint32_t base;

	if (frame == 0) {
		return false;
	}
	callee = esf->extra_info.callee;
	pc = esf->basic.pc & ~1U;
	if (in_code(pc) && in_code(pc - 2U) && *(const uint16_t *)(pc - 2U) == SVC_FATAL) {
		/* The saved address is behind the instruction, and that can be the next function. */
		pc -= 2U;
	} else if (!in_code(pc)) {
		/* A call through a wrong pointer. The caller is in LR. */
		t->address[t->count++] = pc;
		pc = esf->basic.lr & ~1U;
		if (!in_code(pc)) {
			return false;
		}
		from.is_return = true;
	}
	base = frame;
	if (reason == K_ERR_STACK_CHK_FAIL && in_code(pc)) {
		base -= missing_frame(pc);
	}
	from.pc = pc;
	from.lr = esf->basic.lr;
	from.sp = stack_pointer(esf, base);
	from.r4_r11[0] = callee->v1;
	from.r4_r11[1] = callee->v2;
	from.r4_r11[2] = callee->v3;
	from.r4_r11[3] = callee->v4;
	from.r4_r11[4] = callee->v5;
	from.r4_r11[5] = callee->v6;
	from.r4_r11[6] = callee->v7;
	from.r4_r11[7] = callee->v8;
	diag_stack_walk(&from, on_address, &w);
	/* An interrupt starts in assembly code without unwind information. */
	return w.at_end || (!w.stopped && (exception_return(esf) & RETURN_THREAD) == 0);
}

#else /* native_sim */

static uint32_t capture_registers(struct diag_crash *c, unsigned int reason,
				  const struct arch_esf *esf)
{
	ARG_UNUSED(reason);
	ARG_UNUSED(esf);
	c->flags |= k_is_in_isr() ? DIAG_FLAG_INTERRUPT : 0;
	return 0;
}

/* The simulated CPU has no registers. Tests set a trace: eight hexadecimal digits per address. */
static bool capture_trace(struct diag_trace *t, unsigned int reason, const struct arch_esf *esf,
			  uint32_t frame)
{
	const char *hex = CONFIG_DOVECAVE_DIAGNOSTICS_SIM_TRACE;
	uint8_t b[4];

	ARG_UNUSED(reason);
	ARG_UNUSED(esf);
	ARG_UNUSED(frame);
	for (; t->count < DIAG_TRACE_MAX && strlen(hex) >= 8 && hex2bin(hex, 8, b, 4) == 4; hex += 8) {
		t->address[t->count++] = sys_get_be32(b);
	}
	return t->count > 0;
}

#endif

static void capture_thread(struct diag_crash *c)
{
	const char *name = _current == NULL ? NULL : k_thread_name_get(_current);

	if (name == NULL) {
		return;
	}
	for (size_t i = 0; i < DIAG_THREAD_MAX && name[i] != '\0'; i++) {
		c->thread[i] = diag_printable(name[i]);
	}
	if (c->thread[0] != '\0') {
		c->present |= BIT(DIAG_KEY_THREAD);
	}
}

void dovecave_diagnostics_capture(unsigned int reason, const struct arch_esf *esf)
{
	struct diag_region *r = diag_region_get();
	uint32_t frame;
	bool complete;

	if (capture == CAPTURING) {
		/* The capture itself failed. The record is complete or absent, the trace is absent. */
		diag_region_sync();
		sys_reboot(SYS_REBOOT_COLD);
	}
	if (capture == CAPTURED || r == NULL || !recording) {
		return;
	}
	capture = CAPTURING;
	if (!region_ok(r)) {
		region_reset(r);
	}
	if (r->valid == VALID) {
		/* The first crash is the cause of the later ones more often than the reverse. */
		diag_missed_set(r->missed + 1U);
		diag_region_sync();
		capture = CAPTURED;
		return;
	}
	memset(&r->crash, 0, sizeof(r->crash));
	memset(&r->trace, 0, sizeof(r->trace));
	r->trace_crc = ~trace_crc(r);
	r->id_valid = 0;
	if (running.build_id_len == 0) {
		/* A crash in the initialization of a driver. */
		image_read();
	}
	r->crash.kind = DIAG_FAULT;
	r->crash.image = running;
	r->crash.reason = MIN(reason, UINT16_MAX);
	r->crash.uptime_s = (uint32_t)(k_uptime_get() / MSEC_PER_SEC);
	r->crash.present = BIT(DIAG_KEY_REASON) | BIT(DIAG_KEY_UPTIME);
	if (has_code) {
		r->crash.code = code;
		r->crash.present |= BIT(DIAG_KEY_CODE);
	}
	capture_thread(&r->crash);
	frame = capture_registers(&r->crash, reason, esf);
	r->crc = crash_crc(r);
	barrier_dmem_fence_full();
	r->valid = VALID;
	diag_region_sync();

	/* From here on a second fault costs the trace only. */
	complete = capture_trace(&r->trace, reason, esf, frame);
	barrier_dmem_fence_full();
	/* The check value also says whether the trace is complete. */
	r->trace_crc = complete ? trace_crc(r) : trace_crc(r) ^ 1U;
	diag_region_sync();
	capture = CAPTURED;
}

static void on_fatal(unsigned int reason, const struct arch_esf *esf, int courier_reason)
{
	if (courier_reason != 0) {
		code = (uint32_t)courier_reason;
		has_code = true;
	}
	dovecave_diagnostics_capture(reason, esf);
}
COURIER_EXTENSION_DEFINE(dovecave_diagnostics_hook, NULL, NULL, NULL, on_fatal);

/* --- After the start ----------------------------------------------------------------------- */

enum diag_kind diag_pending(void)
{
	return pending;
}

void diag_pending_get(struct diag_crash *crash, struct diag_trace *trace)
{
	const struct diag_region *r = diag_region_get();
	uint32_t crc;

	memset(crash, 0, sizeof(*crash));
	memset(trace, 0, sizeof(*trace));
	if (pending != DIAG_FAULT) {
		crash->kind = pending;
		crash->image = running;
		if (image_unknown) {
			crash->image = (struct diag_image){
				.build_id_len = DIAG_BUILD_ID_MIN,
				.version = "unknown",
			};
		}
		return;
	}
	*crash = r->crash;
	crash->image.build_id_len = MIN(crash->image.build_id_len, DIAG_BUILD_ID_MAX);
	crc = trace_crc(r);
	if ((r->trace_crc == crc || r->trace_crc == (crc ^ 1U)) && r->trace.count <= DIAG_TRACE_MAX) {
		*trace = r->trace;
	}
	if (r->trace_crc != crc) {
		crash->flags |= DIAG_FLAG_INCOMPLETE;
	}
	if (crash->flags != 0) {
		crash->present |= BIT(DIAG_KEY_FLAGS);
	}
}

void diag_pending_image_unknown(void)
{
	image_unknown = true;
}

int diag_pending_id(uint8_t id[DIAG_REPORT_ID])
{
	struct diag_region *r = diag_region_get();

	if (r == NULL || r->id_valid != VALID) {
		int err = courier_extension_random(id, DIAG_REPORT_ID);

		if (err != 0 || r == NULL) {
			return err;
		}
		memcpy(r->id, id, DIAG_REPORT_ID);
		r->id_valid = VALID;
	}
	memcpy(id, r->id, DIAG_REPORT_ID);
	return 0;
}

void diag_pending_release(void)
{
	struct diag_region *r = diag_region_get();

	if (r != NULL) {
		r->valid = 0;
		r->id_valid = 0;
	}
	if (pending != DIAG_NONE) {
		pending = DIAG_NONE;
		/* The bits of the nRF chips stay set until somebody clears them. */
		(void)hwinfo_clear_reset_cause();
		diag_log_clear();
		diag_log_hold(false);
	}
}

void diag_record(bool on)
{
	recording = on;
}

bool diag_recording(void)
{
	return recording;
}

static int region_start(void)
{
	struct diag_region *r;
	uint32_t cause = reset_cause();

	image_read();
	region_find();
	r = diag_region_get();
	if (r == NULL) {
		return -ENODEV;
	}
	if (!region_ok(r)) {
		region_reset(r);
	}
	if (r->valid == VALID && r->crc == crash_crc(r) && r->crash.kind == DIAG_FAULT) {
		pending = DIAG_FAULT;
	} else if ((cause & RESET_WATCHDOG) != 0) {
		pending = DIAG_WATCHDOG;
	} else if ((cause & RESET_CPU_LOCKUP) != 0) {
		pending = DIAG_LOCKUP;
	}
	if (pending != DIAG_FAULT) {
		r->valid = 0;
	}
	if (pending == DIAG_NONE) {
		r->id_valid = 0;
		diag_log_clear();
		diag_log_hold(false);
	}
	return 0;
}
/* After the flash simulator, before the application. */
SYS_INIT(region_start, POST_KERNEL, 99);
