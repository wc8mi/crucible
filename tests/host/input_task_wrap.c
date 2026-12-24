// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/input/input_task.c for radioTaskTest. radioCoreTest.c has its own version of these calls for the UI services, so
// the task's are renamed here; the rest (the scan, the injected keys) are the task's under their own names
#define input_inject_ptt	task_input_inject_ptt
#define input_set_dtmf_block	task_input_set_dtmf_block
#define input_set_keymap	task_input_set_keymap
#define input_set_ptt_block	task_input_set_ptt_block
#define input_set_timing	task_input_set_timing

#include "../../core/input/input_task.c"
