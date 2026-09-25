/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: ISC
 */

#ifndef __NSS_DP_PTP_H__
#define __NSS_DP_PTP_H__

#include <linux/types.h>

/**
 * nss_dp_ptp_pps_cb_t
 *	XGMAC PTP PPS_IN/PPS_OUT interrupt callback typedef.
 *
 *	This callback lets another in-kernel driver be notified each time the
 *	shared PPS_IN or PPS_OUT pulse fires.
 *
 *	Called from threaded-IRQ context with rcu_read_lock() held: the
 *	callback must not sleep or block (no mutex_lock(), no blocking
 *	allocation, etc).
 *
 * @param[in] app_data      Private data passed at registration, returned
 *                          unchanged.
 * @param[in] timestamp_ns  XGMAC system time of the pulse, converted from
 *                          the PHC timescale (TAI, as maintained by
 *                          ptp4l/phc2sys) to UTC (CLOCK_REALTIME)
 *                          nanoseconds using the kernel's TAI-UTC offset.
 *                          If no offset has been set (e.g. phc2sys not
 *                          run), the raw PHC time is passed. See the
 *                          register functions for how each timestamp is
 *                          obtained.
 */
typedef void (*nss_dp_ptp_pps_cb_t)(void *app_data, u64 timestamp_ns);

/**
 * nss_dp_ptp_pps_in_register_cb
 *	Register the XGMAC PTP PPS_IN interrupt callback.
 *
 *	The timestamp is the XGMAC time captured at the PPS_IN edge (hardware
 *	auxiliary snapshot, or a software read of the system time if no
 *	snapshot is available) of the first XGMAC instance that has PPS
 *	capture (PTP_CLK_REQ_EXTTS) enabled. The callback is not called when
 *	no instance has PPS capture enabled or the capture is discarded as a
 *	glitch.
 *
 *	Only one callback can be registered at a time; registering a new one
 *	silently replaces any previously registered callback.
 *
 * @param[in] app_data	Private data passed back to @cb on each call.
 * @param[in] cb	Callback function pointer.
 */
void nss_dp_ptp_pps_in_register_cb(void *app_data, nss_dp_ptp_pps_cb_t cb);

/**
 * nss_dp_ptp_pps_in_unregister_cb
 *	Unregister the XGMAC PTP PPS_IN interrupt callback.
 *
 *	Clears whatever callback is currently registered, regardless of which
 *	caller registered it. On return the callback is no longer running,
 *	so the caller may free its private data.
 */
void nss_dp_ptp_pps_in_unregister_cb(void);

/**
 * nss_dp_ptp_pps_out_register_cb
 *	Register the XGMAC PTP PPS_OUT interrupt callback.
 *
 *	The timestamp is the system time of the XGMAC instance driving
 *	PPS_OUT (PTP_CLK_REQ_PEROUT), read from the interrupt handler. Only a
 *	1 Hz PPS_OUT signal is supported, so the true edge always falls on a
 *	whole second; the nanosecond component reflects IRQ/scheduling
 *	latency between the edge and this read, not sub-second precision of
 *	the pulse itself.
 *
 *	Only one callback can be registered at a time; registering a new one
 *	silently replaces any previously registered callback.
 *
 * @param[in] app_data	Private data passed back to @cb on each call.
 * @param[in] cb	Callback function pointer.
 */
void nss_dp_ptp_pps_out_register_cb(void *app_data, nss_dp_ptp_pps_cb_t cb);

/**
 * nss_dp_ptp_pps_out_unregister_cb
 *	Unregister the XGMAC PTP PPS_OUT interrupt callback.
 *
 *	Clears whatever callback is currently registered, regardless of which
 *	caller registered it. On return the callback is no longer running,
 *	so the caller may free its private data.
 */
void nss_dp_ptp_pps_out_unregister_cb(void);

#endif /* __NSS_DP_PTP_H__ */
