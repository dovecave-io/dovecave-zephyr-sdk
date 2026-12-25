/*
 * Dovecave diagnostics: crash reports and the log lines before a crash.
 *
 * With CONFIG_DOVECAVE_DIAGNOSTICS=y the device sends a report after a crash and a restart. An
 * application calls none of these functions for that. docs/diagnostics.md describes what a report
 * contains, how to find the place in the source and what the device never sends.
 *
 * Experimental. Not tested on hardware.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_DIAGNOSTICS_H_
#define DOVECAVE_DIAGNOSTICS_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/arch/exception.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup dovecave_diagnostics Dovecave diagnostics
 *
 * Threads. The functions may be called from the threads that may call courier/client.h. They can
 * block for some seconds. In a callback of Courier they return -EBUSY.
 * dovecave_diagnostics_capture() is the exception: it is only for a fatal error handler.
 * @{
 */

struct dovecave_diagnostics_status {
	/** Crashes without a report since the last report. */
	uint32_t dropped;
	/** Messages of the present report that the server did not confirm yet. */
	uint8_t waiting;
	/** Crash reports that the device may still make, 0 to 4. It gets one back per hour. */
	uint8_t credits;
	/** State of dovecave_diagnostics_enable(). */
	bool enabled;
};

/**
 * Reads the state.
 * @retval -EAGAIN  before courier_client_start()
 */
int dovecave_diagnostics_status(struct dovecave_diagnostics_status *out);

/**
 * Switch for the user of the device. The value is stored and survives a restart.
 *
 * With false the device makes no report. The call also deletes the waiting report and the recorded
 * log lines. One message of the report can already be in the queue of Courier. It still goes out.
 * As long as it is there, the device makes no other report, also after a call with true.
 *
 * The lines in the RAM are overwritten. The storage cannot overwrite a record: the deleted report
 * stays readable with access to the flash until the storage collects its sector.
 *
 * @return 0, or a negative errno value of the storage. After a failure the old value can be back
 *         after a restart.
 */
int dovecave_diagnostics_enable(bool enabled);

/**
 * Sends the recorded log lines without a crash, for example after an error that the application
 * found itself. Each call writes up to 4 KB of flash and has no limit. The application limits its
 * calls.
 *
 * @retval -ENOTSUP  CONFIG_DOVECAVE_DIAGNOSTICS_LOG is off
 * @retval -ENODATA  no lines
 * @retval -EBUSY    a report waits for the server
 * @retval -EPERM    switched off with dovecave_diagnostics_enable()
 * @retval -EAGAIN   before courier_client_start()
 */
int dovecave_diagnostics_log_send(void);

/**
 * Records the crash. Only for an application with CONFIG_COURIER_RESET_ON_FATAL_ERROR=n: its own
 * k_sys_fatal_error_handler() calls this function first, then LOG_PANIC(), then it resets the
 * device with sys_reboot(). The function writes to RAM only.
 *
 * @param reason, esf  the arguments of k_sys_fatal_error_handler(). esf may be NULL.
 */
void dovecave_diagnostics_capture(unsigned int reason, const struct arch_esf *esf);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* DOVECAVE_DIAGNOSTICS_H_ */
