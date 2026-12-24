// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Everything core/debuglink/debuglink.c calls that a test of one of its commands doesn't look at: each does nothing and
// answers 0. No header is included, so their real types don't matter here. Some live in debuglink's
// other files
#define S(name)	long name(void); long name(void) { return 0; }
S(beep_reset_stats) S(build_features_now) S(build_modes_now) S(build_off) S(build_preset) S(build_start_now)
S(crash_reboot)

S(debuglink_cmd_position)
S(debuglink_crash_service)
S(debuglink_dmr_data_reset) S(debuglink_dmr_diag_line) S(debuglink_dmr_reset) S(debuglink_dstar_reset)
S(debuglink_keyrun_service) S(debuglink_m17_reset) S(debuglink_nxdn_reset) S(debuglink_p25_reset)
S(debuglink_rx2_service) S(debuglink_usb_net_settings) S(debuglink_view_section)
S(debuglink_watchdog_service) S(debuglink_ysf_reset) S(dlog) S(dlog_read) S(gfx_fb_rect) S(gfx_frame_idle)
S(gfx_framebuffer) S(gfx_hold) S(gfx_palette) S(gfx_read_packed) S(gfx_read_rgb565) S(gfx_width) S(hal_delay_ms)
S(hostlink_port_state) S(hostlink_side_frame)
S(hostlink_view) S(hotspot_get_view) S(input_inject_action) S(input_inject_action_hold)
S(input_inject_wake) S(radio_get_view) S(radio_req_bandwidth)
S(radio_req_channel_step) S(radio_req_clear_temporary) S(radio_req_dmr_call_back) S(radio_req_dmr_contact)
S(radio_req_dmr_privacy) S(radio_req_dmr_target) S(radio_req_dmr_target_clear) S(radio_req_monitor)
S(radio_req_power) S(radio_req_reply_cancel) S(radio_req_squelch) S(radio_req_tone) S(radio_req_vfo)
S(radio_req_vfo_set) S(radio_req_vfo_step) S(radio_req_zone) S(radio_req_zone_pos) S(settings_flush)
S(storage_claim_pending) S(storage_claim_request) S(storage_debug_read_allowed) S(storage_lock) S(storage_map)
S(storage_range_foreign) S(storage_region) S(storage_unlock)
S(watchdog_link_busy) S(watchdog_link_watch)
S(dl_mem_allowed) S(dl_reboot_check) S(dl_shot_reply) S(radio_get_state)
#ifndef DL_STUBS_MENU	// debuglinkMenuTest has these for real or looks at them
S(debuglink_cmd_cpkv) S(hostlink_request_usb_network) S(hostlink_side_hold) S(stub_entry_request) S(stub_entry_service)
S(debuglink_cmd_aprs) S(debuglink_cmd_audio_probe) S(debuglink_cmd_chip_reg) S(debuglink_cmd_crash)
S(debuglink_cmd_dmr_data) S(debuglink_cmd_hwopt) S(debuglink_cmd_iddb) S(debuglink_cmd_rx2) S(debuglink_cmd_satellite)
S(debuglink_cmd_snmp) S(debuglink_cmd_support) S(debuglink_cmd_t3) S(debuglink_cmd_watchdog) S(cps_fast_cmd)
S(hostlink_hotspot_exit) S(debuglink_radio_feature_op) S(input_inject_ptt) S(input_inject_keys)
#endif
#undef S
