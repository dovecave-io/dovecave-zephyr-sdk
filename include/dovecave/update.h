/*
 * Dovecave firmware update: signed images over Courier, with a trial boot by MCUboot.
 *
 * With CONFIG_DOVECAVE_FW_UPDATE=y the device takes an update without a call of the application.
 * dovecave/dovecave.h sets a self-test of its own. An application that uses courier/client.h alone
 * sets one with this file. docs/firmware-update.md describes the sequence and the keys.
 *
 * Experimental. The protocol and this implementation have no cryptographic review.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_UPDATE_H_
#define DOVECAVE_UPDATE_H_

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup dovecave_update Dovecave firmware update
 * @{
 */

/**
 * Sets the test of a new image. Call it before courier_client_start().
 *
 * After the trial boot courier_client_start() calls the function, in the same thread, when Bluetooth
 * and Courier run. true keeps the image. false resets the device, and MCUboot restores the previous
 * image. The test has CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S seconds. Without a function the image stays
 * as soon as Courier runs.
 */
void dovecave_update_self_test_set(bool (*test)(void *user_data), void *user_data);

/**
 * State of the update as in fw-status (spec.md of Courier, Appendix A): 0 idle, 5 trial boot,
 * 6 confirmed, 7 rolled back, 8 rejected. Other values are states of the transfer.
 *
 * @return the state, or a negative errno value: -EBUSY in a callback of Courier, -EAGAIN before
 *         courier_client_start()
 */
int dovecave_update_state(void);

/** True while a new image runs for its trial and has no result yet. */
bool dovecave_update_trial_pending(void);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* DOVECAVE_UPDATE_H_ */
