/*
 * Program for the test vectors of the diagnostics. It never runs. The vectors use its
 * addresses, its symbols and its debug information.
 */
typedef __INT32_TYPE__ int32_t;

volatile int32_t channel[4];
volatile int32_t offset;

/* New in this version. All later addresses and line numbers differ from firmware-1. */
__attribute__((noinline)) void calibrate(int32_t value)
{
	offset = value / 3;
}

__attribute__((noinline, noreturn)) void assert_post_action(void)
{
	__builtin_trap();
}

static inline __attribute__((always_inline)) int32_t check_range(int32_t value)
{
	if (value > 1000) {
		__builtin_trap();
	}
	return value;
}

__attribute__((noinline)) int32_t read_sensor(int index)
{
	int32_t value = channel[index & 3];

	return check_range(value) * 2;
}

__attribute__((noinline)) int32_t sample_all(void)
{
	int32_t sum = 0;

	for (int i = 0; i < 4; i++) {
		sum += read_sensor(i);
	}
	return sum;
}

/* The call does not return, so its return address is the start of the next function. */
__attribute__((noinline, noreturn)) void open_valve(void)
{
	channel[0] = 1;
	assert_post_action();
}

__attribute__((noinline)) int32_t report_loop(int32_t last)
{
	int32_t sum = sample_all();

	if (sum == last) {
		open_valve();
	}
	return sum;
}

__attribute__((noreturn)) void z_thread_entry(void)
{
	int32_t last = 0;

	calibrate(7);
	for (;;) {
		last = report_loop(last);
	}
}
