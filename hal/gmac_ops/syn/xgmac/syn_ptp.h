/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: ISC
 */

#ifndef __SYN_PTP_H__
#define __SYN_PTP_H__

#include <linux/types.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/list.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/ptp_clock_kernel.h>
#include <linux/net_tstamp.h>

struct syn_hal_dev;
struct device;
struct dentry;
struct platform_device;
struct ethtool_ts_info;
struct ifreq;
struct syn_ptp_priv;

/*
 * Platform type enumeration for PTP support
 */
enum platform_type {
	PLATFORM_IPQ52XX,	/* IPQ52XX platform */
	PLATFORM_IPQ96XX,	/* IPQ96XX platform */
	PLATFORM_UNKNOWN	/* Unknown platform */
};

/*
 * PPS_IN source selection, cached in syn_ptp_platform_mgr.pps_in_source
 * and selected via the pps_in_source debugfs file.
 *
 * EXT_PHY, PON_MAC and INT_PHY are the IPQ52XX ToP TCSR PPS_IN register
 * values (TCSR value 3 is also decoded as external PHY); they select the
 * PPE input PPS (PPE pps_ctrl.pps_in_sel = 0).
 *
 * XGMAC is a software-only value, never written to TCSR: it selects the
 * PPE port output PPS as the PPS_IN source (PPE pps_ctrl.pps_in_sel = 1),
 * used when ts2phc synchronizes one XGMAC RTC from another XGMAC.
 */
#define SYN_PTP_PPS_IN_SRC_EXT_PHY	0
#define SYN_PTP_PPS_IN_SRC_PON_MAC	1
#define SYN_PTP_PPS_IN_SRC_INT_PHY	2
#define SYN_PTP_PPS_IN_SRC_XGMAC	4

/*
 * Platform PTP Manager (Singleton)
 * Manages shared platform-level PTP resources (GPIO, interrupts, TCSR)
 * that are common across all XGMAC instances on the board
 */
struct syn_ptp_platform_mgr {
	struct mutex lock;		/* Protects platform resources */
	int refcount;			/* Number of registered XGMAC instances */
	/* Platform identification */
	enum platform_type platform;

	/* Shared interrupt resources */
	int pps_in_irq;
	bool pps_in_irq_registered;	/* True if PPS_IN IRQ has been registered */
	int pps_out_irq;
	bool pps_out_irq_registered;	/* True if PPS_OUT IRQ has been registered */
	u32 pps_out_irq_count;		/* Number of PPS_OUT interrupts handled */
	u32 pps_out_late_count;		/* PPS_OUT interrupts read far from the second boundary */

	/*
	 * Instance currently driving the shared PPS_OUT pin (the one that
	 * enabled PTP_CLK_REQ_PEROUT). Used by the PPS_OUT IRQ handler to
	 * read a live system-time snapshot for the registered callback.
	 * Protected by pps_list_lock. Cleared both when PEROUT is disabled
	 * (qcom_nss_ptp_enable()) and when the owning instance is torn down
	 * (syn_ptp_cleanup()), so the shared IRQ handler never dereferences
	 * a freed instance.
	 */
	struct syn_ptp_priv *perout_active_priv;

	/*
	 * PPS0 output mode used by PTP_CLK_REQ_PEROUT, selected via the
	 * pps_out_mode debugfs file: true -> flexible 50% duty-cycle pulse
	 * train (default), false -> fixed 1 Hz digital rollover mode.
	 * Only changed while no instance owns PPS_OUT (perout_active_priv
	 * is NULL), so the mode cannot change under a running output.
	 */
	bool pps_out_flex;

	/*
	 * List of XGMAC instances that currently have PPS capture enabled.
	 * Each entry is a syn_ptp_priv whose pps_enabled flag is true.
	 * Managed by qcom_nss_ptp_enable() via PTP_CLK_REQ_EXTTS.
	 * The IRQ handler iterates this list and delivers a PTP_CLOCK_EXTTS
	 * event to every active instance independently (each XGMAC has its
	 * own AUX FIFO and system-time registers).
	 * Protected by pps_list_lock (spinlock, safe from threaded IRQ context).
	 */
	struct list_head pps_active_list;
	spinlock_t pps_list_lock;		/* Protects pps_active_list */

	/* IPQ52XX-specific TCSR registers and routing */
	void __iomem *tcsr_pps_in;	/* TCSR PPS_IN register mapping */
	void __iomem *tcsr_pps_out;	/* TCSR PPS_OUT register mapping */
	u32 pps_in_source;		/* PPS_IN source (SYN_PTP_PPS_IN_SRC_*) */
	u32 pps_out_source;		/* PPS_OUT source selection (0-1) */

	/* SPARE2 register for PPS output enable control */
	void __iomem *spare2;		/* SPARE2 register mapping */

	/* Platform device for sysfs */
	struct device *dev;		/* First XGMAC's device for sysfs */
};

/*
 * TX timestamp FIFO entry
 * Stores timestamp read from hardware FIFO indexed by packet ID
 */
struct syn_ptp_tx_ts_entry {
	u64 timestamp_ns;	/* Combined seconds + nanoseconds */
	u16 pkt_id;		/* 10-bit packet ID (1-1023) */
	ktime_t capture_time;	/* When we read it from HW (for stale detection) */
	bool valid;		/* Entry contains valid timestamp */
};

/*
 * PTP private data structure (Per-XGMAC instance)
 * Each XGMAC has its own PHC device but shares platform resources
 */
struct syn_ptp_priv {
	/* PHC device (per-XGMAC) */
	struct ptp_clock *clock;	/* PTP clock device handle */
	struct ptp_clock_info caps;	/* PTP clock capabilities and callbacks */
	struct ptp_pin_desc pin;	/* PPS PIN */

	/* Back pointers */
	struct syn_hal_dev *shd;	/* Back pointer to HAL device */
	struct device *dev;		/* Platform device for device operations */

	/* Reference to platform manager */
	struct syn_ptp_platform_mgr *platform_mgr;

	/*
	 * Node for platform_mgr->pps_active_list.
	 * Added to the list when PPS capture is enabled (PTP_CLK_REQ_EXTTS on=1),
	 * removed when disabled or during cleanup.
	 * Initialized with INIT_LIST_HEAD so list_del_init() is always safe.
	 */
	struct list_head pps_list_node;
	bool pps_quiesced;		/* Set by cleanup under pps_list_lock; blocks re-adding to shared PPS state */

	/* Per-XGMAC state */
	spinlock_t lock;		/* Spinlock to protect fast IRQ-context paths (gettimex, IRQ handler, pps_enabled) */
	struct mutex ts_ctl_mutex;	/* Mutex to serialize SYN_MAC_TS_CTL register operations (adjfine/adjtime/settime) */
	bool pps_enabled;		/* PPS capture enabled flag */
	bool perout_enabled;		/* Flexible PPS pulse train running, never in fixed mode (ts_ctl_mutex) */
	struct hwtstamp_config tstamp_config;	/* Current hardware timestamp configuration */
	u32 ptp_clock_rate;		/* PTP clock frequency in Hz (same as MAC clock) */
	u32 ssinc;			/* Sub-second increment in nanoseconds (may be rounded up) */
	u32 default_addend;		/* Default addend value for frequency adjustment */

	/* TX timestamp FIFO management (8 entries matching HW FIFO depth) */
	struct syn_ptp_tx_ts_entry tx_ts_queue[8];
	spinlock_t tx_ts_lock;		/* Protects TX timestamp queue */

	/* Statistics for monitoring and debugging */
	u32 tx_ts_fifo_full_count;	/* Number of times FIFO was full */
	u32 tx_ts_match_success;	/* Successful timestamp matches */
	u32 tx_ts_match_fail;		/* Failed timestamp matches */
	u32 tx_ts_stale_count;		/* Stale timestamps discarded */
	u32 tx_ts_slot_conflict_count;	/* Slot conflicts/overwrites */

	/* RX timestamp statistics */
	u32 rx_ts_success;		/* Successfully captured RX timestamps */
	u32 rx_ts_filtered;		/* Packets filtered out (not timestamped) */

	/* Auxiliary (external) timestamp statistics for ts2phc PHY→XGMAC sync */
	u32 aux_ts_hw_count;		/* Hardware FIFO entries delivered as EXTTS events */
	u32 aux_ts_sw_fallback;		/* Fallbacks to software timestamp (FIFO empty) */
	u32 aux_ts_missed;		/* FIFO overflow: ATSSTM bit set */
	u32 aux_ts_glitch;		/* PPS captures far from second boundary after sync */
	bool aux_ts_was_synced;		/* True once a hw ts was seen near a second boundary */
	bool aux_ts_stm_pending;	/* ATSSTM consumed by a non-PPS TS_STATUS read */

	/* Debugfs support */
	struct dentry *ptp_dentry;	/* PTP debugfs entry */
};

/*
 * External PTP function declarations
 */
int syn_ptp_init(struct syn_hal_dev *shd, struct platform_device *pdev);
void syn_ptp_cleanup(struct syn_hal_dev *shd);
int syn_ptp_get_ts_info(struct syn_hal_dev *shd, struct ethtool_ts_info *info);
int syn_ptp_hwtstamp_set(void *hal_ctx, struct ifreq *ifr);
int syn_ptp_hwtstamp_get(void *hal_ctx, struct ifreq *ifr);

#endif /*__SYN_PTP_H__*/
