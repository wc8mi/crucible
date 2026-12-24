// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/radio/radio_task.c for radioTaskTest. radioCoreTest.c has its own version of these calls for the UI services,
// straight into its state machine, so the task's are renamed here; the rest (every PTT and calibration menu call) are the
// task's under their own names
#define radio_dtmf_ready	task_radio_dtmf_ready
#define radio_get_channel_profile	task_radio_get_channel_profile
#define radio_get_dual	task_radio_get_dual
#define radio_get_scan_heard	task_radio_get_scan_heard
#define radio_get_settings	task_radio_get_settings
#define radio_get_state	task_radio_get_state
#define radio_get_vfo	task_radio_get_vfo
#define radio_get_view	task_radio_get_view
#define radio_req_beep	task_radio_req_beep
#define radio_req_beep_after	task_radio_req_beep_after
#define radio_req_clear_temporary	task_radio_req_clear_temporary
#define radio_req_dmr_color_code	task_radio_req_dmr_color_code
#define radio_req_dmr_focus	task_radio_req_dmr_focus
#define radio_req_dmr_hear_all	task_radio_req_dmr_hear_all
#define radio_req_dmr_privacy	task_radio_req_dmr_privacy
#define radio_req_dmr_target	task_radio_req_dmr_target
#define radio_req_dmr_target_clear	task_radio_req_dmr_target_clear
#define radio_req_dmr_timeslot	task_radio_req_dmr_timeslot
#define radio_req_dtmf	task_radio_req_dtmf
#define radio_req_dual	task_radio_req_dual
#define radio_req_dual_hear_all	task_radio_req_dual_hear_all
#define radio_req_mic_input	task_radio_req_mic_input
#define radio_req_mode	task_radio_req_mode
#define radio_req_monitor	task_radio_req_monitor
#define radio_req_reload	task_radio_req_reload
#define radio_req_retune	task_radio_req_retune
#define radio_req_roam	task_radio_req_roam
#define radio_req_say	task_radio_req_say
#define radio_req_scan	task_radio_req_scan
#define radio_req_scan_dual	task_radio_req_scan_dual
#define radio_req_scan_heard	task_radio_req_scan_heard
#define radio_req_scan_vfo	task_radio_req_scan_vfo
#define radio_req_tone_burst	task_radio_req_tone_burst
#define radio_req_vfo_copy	task_radio_req_vfo_copy
#define radio_req_vfo_copy_checked	task_radio_req_vfo_copy_checked
#define radio_req_vfo_sfr	task_radio_req_vfo_sfr
#define radio_req_vfo_step_size	task_radio_req_vfo_step_size
#define radio_req_vfo_tx	task_radio_req_vfo_tx
#define radio_req_vibrate	task_radio_req_vibrate
#define radio_req_volume	task_radio_req_volume
#define radio_req_volume_hold	task_radio_req_volume_hold
#define radio_req_volume_override	task_radio_req_volume_override
#define radio_req_zone	task_radio_req_zone
#define radio_req_zone_pos	task_radio_req_zone_pos
#define radio_set_settings	task_radio_set_settings
#define radio_view_serial	task_radio_view_serial

#include "../../core/radio/radio_task.c"
