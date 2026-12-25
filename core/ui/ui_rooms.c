// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// WIRES-X UI (docs/spec/ysf.md 9): dedicated status and action screen (node, current room, connection state at a
// glance), room browsing and search, persisted favorites (CODEPLUG_KEY_YSF_WX_FAV), and session recent rooms.
#include "config.h"
#if CONFIG_YSF
#include "ui_nav.h"
#include "ui_screens.h"
#include "ui_svc.h"
#include "gfx.h"
#include "board.h"
#include "fmt.h"
#include "i18n.h"
#include <string.h>

#define WEAK		__attribute__((weak))
#define WX_ID_DIGITS	5
#define WX_ID_MAX	99999u
#define WX_NAME_LEN	16u
#define WX_FAV_MAX	UI_WX_FAV_MAX
#define WX_RECENT_MAX	8u
#define WX_FAV_BYTES	(UI_WX_FAV_MAX * UI_WX_FAV_REC_BYTES)

_Static_assert(WX_NAME_LEN + 1u == sizeof(((ysf_wx_room_t *)0)->name), "WIRES-X room name length");

WEAK bool ui_svc_ysf_wx(uint8_t cmd, uint32_t arg, const char *text)
{
	(void)cmd; (void)arg; (void)text;
	return false;
}
WEAK void ui_svc_ysf_wx_state(radio_ysf_wx_t *out) { memset(out, 0, sizeof *out); out->asked_cmd = YSF_WX_NONE; }
WEAK bool ui_svc_ysf_wx_room(uint8_t i, ysf_wx_room_t *out) { (void)i; (void)out; return false; }

typedef struct {
	uint8_t id[3];			// 24-bit LE room ID (1..99999)
	char name[WX_NAME_LEN];		// up to 16 ASCII bytes, NUL-padded
} wx_recent_t;

_Static_assert(WX_ID_MAX < (1u << 24), "WIRES-X room ID fits in 24 bits");

typedef struct {
	ui_item_t it;
	char a[48], b[48], c[48];
} wx_draw_scratch_t;

_Static_assert(sizeof(wx_draw_scratch_t) <= UI_DRAW_SCRATCH_MIN, "WIRES-X draw scratch fits");

enum {
	WX_STATUS,
	WX_ROOMS,
#if CONFIG_CHANNEL_EDIT
	WX_SEARCH,
#endif
	WX_FAV,
	WX_RECENT,
	WX_ROOM_ID,
	WX_CONNECT,
	WX_DISCONNECT,
	WX_DGID,
	WX_COUNT
};

// Link action outcome remembered once a connect or disconnect reply lands, cleared on the next command
enum { WX_FB_NONE, WX_FB_CONNECTED, WX_FB_CONNECT_FAIL, WX_FB_DISCONNECTED, WX_FB_STILL_CONNECTED };

static radio_ysf_wx_t wx;
static uint32_t room_id;
static uint32_t asked_arg;
static uint8_t id_len;
static bool id_editing, id_step;
static uint8_t dg_edit, dg_len;
static bool dg_editing;
static uint8_t asked_cmd = YSF_WX_NONE;
static uint32_t asked_serial;
static uint8_t link_fb;
static uint16_t asked_list_first = 1;
static uint32_t asked_ms;
static bool timed_out;
#if CONFIG_CHANNEL_EDIT
static char search_text[YSF_WX_TEXT_LEN + 1];
#endif

// Favorites kept directly in their 20-byte packed KV record layout (no separate decode buffer)
static uint8_t favs[WX_FAV_BYTES] RFOUNDRY_COLD_RAM;
static uint8_t fav_count;
static uint8_t fav_serial;
static bool fav_loaded;
static bool fav_unread;		// the list couldn't be read: shown empty, never written back
static bool fav_dirty;

static wx_recent_t recents[WX_RECENT_MAX];
static uint8_t recent_count;
static uint32_t pending_conn_id;
static char pending_conn_name[WX_NAME_LEN + 1];

static uint32_t parse_room_id(const char *s)
{
	if (s == NULL || s[0] == '\0')
		return 0;
	uint32_t id = 0;
	for (int i = 0; s[i] >= '0' && s[i] <= '9' && i < WX_ID_DIGITS; i++)
		id = id * 10u + (uint32_t)(s[i] - '0');
	return id <= WX_ID_MAX ? id : 0;
}

static bool asking_list(void)
{
	return asked_cmd == YSF_WX_ALL || asked_cmd == YSF_WX_SEARCH;
}

static uint32_t reply_serial(void)
{
	return asking_list() ? wx.list_serial : asked_cmd == YSF_WX_DX ? wx.status_serial : wx.link_serial;
}

static bool pending(void)
{
	if (asked_cmd == YSF_WX_NONE)
		return false;
	if (asking_list())
		return reply_serial() == asked_serial || wx.search != (asked_cmd == YSF_WX_SEARCH);
	return reply_serial() == asked_serial;
}

static bool waiting(void)
{
	return pending() && ui_st.now_ms - asked_ms < RADIO_YSF_WX_WAIT_MS;
}

static bool no_answer(void)
{
	return pending() && ui_st.now_ms - asked_ms >= RADIO_YSF_WX_WAIT_MS;
}

// --- Favorites (persisted in CODEPLUG_KEY_YSF_WX_FAV) and session recent rooms ---

static void name16_set(char dst[WX_NAME_LEN], const char *src)
{
	memset(dst, 0, WX_NAME_LEN);
	if (src == NULL)
		return;
	for (size_t k = 0; k < WX_NAME_LEN && src[k] != '\0'; k++)
		dst[k] = src[k];
}

static void name16_copy_z(char *dst, size_t cap, const char *src)
{
	if (cap == 0)
		return;
	size_t n = 0;
	if (src != NULL) {
		while (n < WX_NAME_LEN && n + 1u < cap && src[n] != '\0') {
			dst[n] = src[n];
			n++;
		}
	}
	dst[n] = '\0';
}

static void sb_name16(sbuf_t *b, const char *s)
{
	if (s == NULL)
		return;
	for (size_t k = 0; k < WX_NAME_LEN && s[k] != '\0'; k++)
		sb_chr(b, s[k]);
}

static uint32_t fav_id(uint8_t i)
{
	const uint8_t *p = favs + (size_t)i * UI_WX_FAV_REC_BYTES;
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const char *fav_name(uint8_t i)
{
	return (const char *)(favs + (size_t)i * UI_WX_FAV_REC_BYTES + 4u);
}

static void fav_put(uint8_t i, uint32_t id, const char *name)
{
	uint8_t *p = favs + (size_t)i * UI_WX_FAV_REC_BYTES;
	p[0] = (uint8_t)id;
	p[1] = (uint8_t)(id >> 8);
	p[2] = (uint8_t)(id >> 16);
	p[3] = (uint8_t)(id >> 24);
	name16_set((char *)(p + 4u), name);
}

static int fav_find(uint32_t id)
{
	if (id == 0)
		return -1;
	for (uint8_t i = 0; i < fav_count; i++) {
		if (fav_id(i) == id)
			return (int)i;
	}
	return -1;
}

static uint32_t recent_id(uint8_t i)
{
	const uint8_t *p = recents[i].id;
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static void recent_set_id(wx_recent_t *e, uint32_t id)
{
	e->id[0] = (uint8_t)id;
	e->id[1] = (uint8_t)(id >> 8);
	e->id[2] = (uint8_t)(id >> 16);
}

static int recent_find(uint32_t id)
{
	if (id == 0)
		return -1;
	for (uint8_t i = 0; i < recent_count; i++) {
		if (recent_id(i) == id)
			return (int)i;
	}
	return -1;
}

__attribute__((noinline)) static void fav_save(void)
{
	uint16_t len = (uint16_t)(fav_count * UI_WX_FAV_REC_BYTES);
	if (ui_svc_ysf_wx_fav_save(favs, len)) {
		fav_dirty = false;
		fav_serial = ui_svc_ysf_wx_fav_serial();
	} else {
		fav_dirty = true;
	}
}

void ui_rooms_poll(void)
{
	if (fav_dirty)
		fav_save();
}

__attribute__((noinline)) static void fav_load(void)
{
	if (fav_dirty) {
		fav_save();
		if (fav_dirty)
			return;
	}
	uint8_t ser = ui_svc_ysf_wx_fav_serial();
	if (fav_loaded && ser == fav_serial)
		return;
	fav_loaded = true;
	fav_serial = ser;
	fav_dirty = false;
	fav_count = 0;
	cp_got_t got = ui_svc_ysf_wx_fav_load(favs, sizeof favs);
	fav_unread = cp_is_unread(got);
	int len = unread_as_no_length(got);
	if (len <= 0)
		return;
	if (len > (int)sizeof favs)
		len = (int)sizeof favs;
	int n = len / (int)UI_WX_FAV_REC_BYTES;
	if (n > (int)WX_FAV_MAX)
		n = (int)WX_FAV_MAX;
	for (int i = 0; i < n; i++) {
		const uint8_t *p = favs + (size_t)i * UI_WX_FAV_REC_BYTES;
		uint32_t id = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
			      ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
		if (id == 0 || id > WX_ID_MAX || fav_find(id) >= 0)
			continue;
		uint8_t *dst = favs + (size_t)fav_count * UI_WX_FAV_REC_BYTES;
		if (dst != p)
			memmove(dst, p, UI_WX_FAV_REC_BYTES);
		// Spec 3.5: 16-byte ASCII name is zero-padded after the first NUL; full 16-char names stay intact
		uint8_t *nm = dst + 4u;
		uint8_t *nul = memchr(nm, '\0', WX_NAME_LEN);
		if (nul != NULL)
			memset(nul, 0, WX_NAME_LEN - (size_t)(nul - nm));
		fav_count++;
	}
}

static void recent_note(uint32_t id, const char *name)
{
	if (id == 0 || id > WX_ID_MAX)
		return;
	int pos = recent_find(id);
	wx_recent_t e;
	recent_set_id(&e, id);
	if (name != NULL && name[0] != '\0') {
		name16_set(e.name, name);
	} else if (pos >= 0) {
		memcpy(e.name, recents[pos].name, WX_NAME_LEN);
	} else {
		fav_load();
		int fp = fav_find(id);
		name16_set(e.name, fp >= 0 ? fav_name((uint8_t)fp) : NULL);
	}
	if (pos >= 0) {
		for (int i = pos; i > 0; i--)
			recents[i] = recents[i - 1];
		recents[0] = e;
		return;
	}
	uint8_t n = recent_count < WX_RECENT_MAX ? recent_count : (uint8_t)(WX_RECENT_MAX - 1u);
	for (int i = (int)n; i > 0; i--)
		recents[i] = recents[i - 1];
	recents[0] = e;
	if (recent_count < WX_RECENT_MAX)
		recent_count++;
}

static void name_learn(uint32_t id, const char *name)
{
	if (id == 0 || name == NULL || name[0] == '\0')
		return;
	int rp = recent_find(id);
	if (rp >= 0 && recents[rp].name[0] == '\0')
		name16_set(recents[rp].name, name);
	fav_load();
	int fp = fav_find(id);
	if (fp >= 0 && fav_name((uint8_t)fp)[0] == '\0') {
		name16_set((char *)(favs + (size_t)fp * UI_WX_FAV_REC_BYTES + 4u), name);
		fav_save();
	}
}

static bool fav_toggle(uint32_t id, const char *name)
{
	fav_loaded = fav_loaded && !fav_unread;	// look again
	fav_load();
	if (fav_unread) {
		ui_svc_ysf_wx_fav_refused();
		return false;
	}
	if (id == 0 || id > WX_ID_MAX) {
		ui_toast(TR(WX_TOAST_NO_ROOM, "No room to save"));
		return false;
	}
	int pos = fav_find(id);
	if (pos >= 0) {
		uint8_t tail = (uint8_t)(fav_count - (uint8_t)pos - 1u);
		if (tail != 0)
			memmove(favs + (size_t)pos * UI_WX_FAV_REC_BYTES,
				favs + (size_t)(pos + 1) * UI_WX_FAV_REC_BYTES,
				(size_t)tail * UI_WX_FAV_REC_BYTES);
		fav_count--;
		fav_save();
		ui_toast(TR(WX_TOAST_FAV_REMOVED, "Removed from favorites"));
		ui_dirty();
		return true;
	}
	if (fav_count >= WX_FAV_MAX) {
		ui_toast(TR(WX_TOAST_FAV_FULL, "Favorites full"));
		return false;
	}
	const char *nm = (name != NULL && name[0] != '\0') ? name : NULL;
	if (nm == NULL) {
		int rp = recent_find(id);
		if (rp >= 0)
			nm = recents[rp].name;
	}
	fav_put(fav_count, id, nm);
	fav_count++;
	fav_save();
	ui_toast(TR(WX_TOAST_FAV_ADDED, "Added to favorites"));
	ui_dirty();
	return true;
}

// Active room candidate for saving to favorites from the main screen or Favorites screen
static bool active_room(uint32_t *out_id, const char **out_name)
{
	uint32_t cur = parse_room_id(wx.room_id);
	if (cur != 0 && (wx.connected || !wx.link_known)) {
		*out_id = cur;
		*out_name = wx.room_name;
		return true;
	}
	if (room_id != 0) {
		*out_id = room_id;
		*out_name = (cur == room_id && wx.room_name[0] != '\0') ? wx.room_name : "";
		return true;
	}
	return false;
}

// --- Node state polling & command dispatch ---

static void wx_sync(void)
{
	uint32_t was_serial = wx.serial;
	uint32_t was_status = wx.status_serial;
	uint32_t was_link = wx.link_serial;
	bool was_connected = wx.connected;
	bool was_link_known = wx.link_known;
	bool was_pending = pending();
	char was_room[sizeof wx.room_id];
	str_copy(was_room, sizeof was_room, wx.room_id);
	ui_svc_ysf_wx_state(&wx);
	if (wx.link_serial != was_link) {
		if (was_pending && asked_cmd == YSF_WX_CONNECT)
			link_fb = wx.link_known ? (wx.connected ? WX_FB_CONNECTED : WX_FB_CONNECT_FAIL) : WX_FB_NONE;
		else if (was_pending && asked_cmd == YSF_WX_DISCONNECT)
			link_fb = wx.link_known ? (wx.connected ? WX_FB_STILL_CONNECTED : WX_FB_DISCONNECTED) : WX_FB_NONE;
		else
			link_fb = WX_FB_NONE;
	} else if (wx.status_serial != was_status ||
		   (wx.serial != was_serial &&
		    (wx.connected != was_connected || wx.link_known != was_link_known ||
		     strcmp(wx.room_id, was_room) != 0))) {
		link_fb = WX_FB_NONE;
	}
	if (!wx.node_call[0] || !wx.link_known)
		link_fb = WX_FB_NONE;
	else if ((link_fb == WX_FB_CONNECT_FAIL || link_fb == WX_FB_DISCONNECTED) && wx.connected)
		link_fb = WX_FB_NONE;
	else if ((link_fb == WX_FB_CONNECTED || link_fb == WX_FB_STILL_CONNECTED) && !wx.connected)
		link_fb = WX_FB_NONE;
	if (wx.serial != was_serial) {
		if (wx.link_known && wx.connected) {
			uint32_t rid = parse_room_id(wx.room_id);
			if (rid == 0 && wx.link_serial != was_link && was_pending && asked_cmd == YSF_WX_CONNECT)
				rid = pending_conn_id;
			if (rid != 0) {
				const char *rname = wx.room_name;
				if (rname[0] == '\0' && rid == pending_conn_id)
					rname = pending_conn_name;
				recent_note(rid, rname);
				name_learn(rid, rname);
			}
		}
	}
	if (wx.link_serial != was_link && was_pending && asked_cmd == YSF_WX_CONNECT) {
		pending_conn_id = 0;
		pending_conn_name[0] = '\0';
	}
	bool to = no_answer();
	if (wx.serial != was_serial || to != timed_out || (was_pending && !pending())) {
		timed_out = to;
		ui_dirty();
	}
}

void ui_rooms_tick(void)
{
	wx_sync();
}

void ui_rooms_reset(void)
{
	memset(&wx, 0, sizeof wx);
	wx.asked_cmd = YSF_WX_NONE;
	room_id = 0;
	asked_arg = 0;
	id_len = 0;
	id_editing = id_step = false;
	dg_edit = dg_len = 0;
	dg_editing = false;
	asked_cmd = YSF_WX_NONE;
	asked_serial = 0;
	link_fb = WX_FB_NONE;
	asked_list_first = 1;
	asked_ms = 0;
	timed_out = false;
#if CONFIG_CHANNEL_EDIT
	search_text[0] = '\0';
#endif
	memset(favs, 0, sizeof favs);
	fav_count = 0;
	fav_serial = 0;
	fav_loaded = false;
	fav_dirty = false;
	memset(recents, 0, sizeof recents);
	recent_count = 0;
	pending_conn_id = 0;
	pending_conn_name[0] = '\0';
}

static bool send_cmd(uint8_t cmd, uint32_t arg, const char *text)
{
	if (!ui_svc_ysf_wx(cmd, arg, text)) {
		ui_toast(TR(WX_TOAST_YSF_ONLY, "WIRES-X needs a YSF channel"));
		return false;
	}
	ui_svc_ysf_wx_state(&wx);
	asked_cmd = cmd;
	asked_arg = arg;
	if (cmd != YSF_WX_CONNECT) {
		pending_conn_id = 0;
		pending_conn_name[0] = '\0';
	}
	if (cmd == YSF_WX_ALL)
		asked_list_first = (uint16_t)(arg >= 1 && arg <= 999 ? arg : 1);
	asked_serial = reply_serial();
	asked_ms = ui_st.now_ms;
	timed_out = false;
	link_fb = WX_FB_NONE;
	ui_dirty();
	return true;
}

static bool connect_room(uint32_t id, const char *name)
{
	if (id == 0 || id > WX_ID_MAX) {
		ui_toast(TR(WX_TOAST_ROOM_ID_FIRST, "Type a room ID first"));
		return false;
	}
	room_id = id;
	id_len = WX_ID_DIGITS;
	id_editing = id_step = false;
	pending_conn_id = id;
	name16_copy_z(pending_conn_name, sizeof pending_conn_name, name);
	if (!send_cmd(YSF_WX_CONNECT, id, NULL)) {
		pending_conn_id = 0;
		pending_conn_name[0] = '\0';
		return false;
	}
	return true;
}

// --- Main WIRES-X screen (SCR_ROOMS) ---

static uint16_t wx_count(void)
{
	return WX_COUNT;
}

static void wx_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t labels[WX_COUNT] = {
		TRN(WX_ROW_STATUS, "Node status"),
		TRN(WX_ROW_ROOM_LIST, "Room list"),
#if CONFIG_CHANNEL_EDIT
		TRN(WX_ROW_SEARCH, "Search"),
#endif
		TRN(WX_ROW_FAVORITES, "Favorites"),
		TRN(WX_ROW_RECENT, "Recent rooms"),
		TRN(WX_LABEL_ROOM_ID, "Room ID"),
		TRN(WX_ROW_CONNECT, "Connect"),
		TRN(WX_ROW_DISCONNECT, "Disconnect"),
		TRX(QUICK_LABEL_DGID, "DG-ID"),
	};
	str_copy(it->label, sizeof it->label, tr(labels[i]));
	sbuf_t b;
	sb_init(&b, it->value, sizeof it->value);
	switch (i) {
	case WX_ROOMS:
		if (wx.rooms_total && !wx.search)
			sb_u32(&b, wx.rooms_total, 1);
		break;
	case WX_FAV:
		fav_load();
		if (fav_count)
			sb_u32(&b, fav_count, 1);
		break;
	case WX_RECENT:
		if (recent_count)
			sb_u32(&b, recent_count, 1);
		break;
	case WX_ROOM_ID:
		if (id_editing) {
			it->flags |= UI_ITEM_EDIT;
			if (id_len)
				sb_u32(&b, room_id, id_len);
			sb_chr(&b, '_');
		} else if (room_id) {
			sb_u32(&b, room_id, WX_ID_DIGITS);
		} else {
			sb_str(&b, TR(VALUE_NOT_SET, "Not set"));
		}
		break;
	case WX_CONNECT:
		if (room_id)
			sb_u32(&b, room_id, WX_ID_DIGITS);
		break;
	case WX_DGID:
		sb_u32(&b, dg_editing ? dg_edit : ui_view()->ysf.tx_dgid, 2);
		if (dg_editing)
			it->flags |= UI_ITEM_EDIT;
		break;
	default:
		break;
	}
}

#if CONFIG_CHANNEL_EDIT
static void search_kept(void)
{
	if (search_text[0] != '\0' && send_cmd(YSF_WX_SEARCH, 0, search_text))
		ui_push(SCR_ROOM_LIST, 0);
}
#endif

static void wx_select(uint16_t i, bool hold)
{
	if (id_editing && i != WX_ROOM_ID)
		id_editing = id_step = false;
	if (dg_editing && i != WX_DGID)
		dg_editing = false;
	switch (i) {
	case WX_STATUS:
		send_cmd(YSF_WX_DX, 0, NULL);
		break;
	case WX_ROOMS:
		if (send_cmd(YSF_WX_ALL, 1, NULL))
			ui_push(SCR_ROOM_LIST, 0);
		break;
#if CONFIG_CHANNEL_EDIT
	case WX_SEARCH:
		search_text[0] = '\0';
		ui_menus_text(search_text, YSF_WX_TEXT_LEN, search_kept);
		break;
#endif
	case WX_FAV:
		fav_load();
		ui_push(SCR_WX_FAV, 0);
		break;
	case WX_RECENT:
		ui_push(SCR_WX_RECENT, 0);
		break;
	case WX_ROOM_ID:
		if (hold && room_id != 0) {
			connect_room(room_id, NULL);
			break;
		}
		id_editing = !id_editing;
		id_step = id_editing;
		if (id_editing && room_id != 0 && id_len == 0)
			id_len = WX_ID_DIGITS;
		ui_dirty();
		break;
	case WX_CONNECT:
		connect_room(room_id, NULL);
		break;
	case WX_DISCONNECT:
		send_cmd(YSF_WX_DISCONNECT, 0, NULL);
		break;
	case WX_DGID:
		if (dg_editing) {
			const radio_view_t *v = ui_view();
			(void)ui_svc_ysf_dgid(dg_edit, v->vfo ? 0 : v->channel_number);
			dg_editing = false;
		} else {
			dg_edit = ui_view()->ysf.tx_dgid;
			dg_len = 0;
			dg_editing = true;
		}
		ui_dirty();
		break;
	default:
		break;
	}
}

static bool wx_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG;
	if (ev->action == ACT_CONTEXT && ev->gesture == GESTURE_PRESS) {
		uint32_t id = 0;
		const char *name = NULL;
		if (active_room(&id, &name))
			fav_toggle(id, name);
		else
			ui_toast(TR(WX_TOAST_NO_ROOM, "No room to save"));
		return true;
	}
	if (dg_editing) {
		if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9 && press) {
			if (dg_len >= 2) {
				dg_edit = 0;
				dg_len = 0;
			}
			dg_edit = (uint8_t)((dg_edit * 10u + (uint8_t)(ev->action - ACT_DIGIT_0)) % 100u);
			dg_len++;
			ui_dirty();
			return true;
		}
		if ((ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) &&
		    (ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_REPEAT)) {
			int d = ev->action == ACT_NAV_UP ? 1 : -1;
			dg_edit = (uint8_t)((dg_edit + 100 + d) % 100);
			dg_len = 0;
			ui_dirty();
			return true;
		}
		if (ev->action == ACT_ENC_STEP && ev->gesture == GESTURE_DOWN) {
			int step = ev->value ? ev->value : 1;
			int v = ((int)dg_edit + step) % 100;
			dg_edit = (uint8_t)(v < 0 ? v + 100 : v);
			dg_len = 0;
			ui_dirty();
			return true;
		}
		if (ev->action == ACT_BACK && ev->gesture == GESTURE_PRESS) {
			dg_editing = false;
			ui_dirty();
			return true;
		}
		return false;
	}
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9 && press) {
		if (!id_editing || id_len >= WX_ID_DIGITS) {
			room_id = 0;
			id_len = 0;
		}
		room_id = room_id * 10u + (uint32_t)(ev->action - ACT_DIGIT_0);
		id_len++;
		id_editing = true;
		id_step = false;
		ui_frame()->focus = WX_ROOM_ID;
		ui_dirty();
		return true;
	}
	if (id_editing) {
		if ((ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) &&
		    (ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_REPEAT)) {
			if (!id_step) {
				id_editing = false;
				return false;	// finish digit entry and let Up/Down move to Connect or Recent
			}
			int d = ev->action == ACT_NAV_UP ? 1 : -1;
			if (room_id == 0)
				room_id = d > 0 ? 1u : WX_ID_MAX;
			else if (d > 0)
				room_id = room_id >= WX_ID_MAX ? 1u : room_id + 1u;
			else
				room_id = room_id <= 1u ? WX_ID_MAX : room_id - 1u;
			id_len = WX_ID_DIGITS;
			ui_dirty();
			return true;
		}
		if (ev->action == ACT_ENC_STEP && ev->gesture == GESTURE_DOWN) {
			int step = ev->value ? ev->value : 1;
			int32_t v = (int32_t)room_id + step;
			if (v <= 0)
				v = (int32_t)WX_ID_MAX + v;
			else if (v > (int32_t)WX_ID_MAX)
				v -= (int32_t)WX_ID_MAX;
			room_id = (uint32_t)(v < 1 ? 1 : v);
			id_len = WX_ID_DIGITS;
			ui_dirty();
			return true;
		}
		if (ev->action == ACT_BACK && ev->gesture == GESTURE_PRESS) {
			if (id_len) {
				room_id /= 10u;
				id_len--;
			} else {
				id_editing = id_step = false;
			}
			ui_dirty();
			return true;
		}
	}
	return false;
}

static const char *wx_hint(void)
{
	if (dg_editing)
		return TR(WX_HINT_DGID,
			TEXT_ALT_OPEN "0-9/Up/Dn  OK set  Back"
			TEXT_ALT_NEXT "0-9 OK set  Back"
			TEXT_ALT_NEXT "OK set  Back" TEXT_ALT_CLOSE);
	if (id_editing)
		return TR(WX_HINT_ROOM_ID,
			TEXT_ALT_OPEN "0-9/Up/Dn  OK done  Back"
			TEXT_ALT_NEXT "0-9 OK done  Back"
			TEXT_ALT_NEXT "OK done  Back" TEXT_ALT_CLOSE);
	return TR(WX_HINT_MAIN,
		TEXT_ALT_OPEN "0-9 ID  OK run  # Fav  Back"
		TEXT_ALT_NEXT "0-9 ID  OK  # Fav  Back"
		TEXT_ALT_NEXT "OK run  Back" TEXT_ALT_CLOSE);
}

// --- At-a-glance WIRES-X status card & action list drawing ---

static void wx_state_badge(const char **word, color_t *bg, color_t *fg, bool *solid_mono)
{
	const char *s;
	*solid_mono = true;
	if (waiting()) {
		s = TR(WX_STATE_WAITING, "Waiting");
		*bg = ui_col.warn;
		*fg = ui_col.pill_dark_fg;
	} else if (no_answer()) {
		s = TR(WX_STATE_NO_REPLY, "No reply");
		*bg = ui_col.warn;
		*fg = ui_col.pill_dark_fg;
	} else if (link_fb == WX_FB_CONNECT_FAIL) {
		s = TR(WX_STATE_FAILED, "Failed");
		*bg = ui_col.warn;
		*fg = ui_col.pill_dark_fg;
	} else if (!wx.node_call[0]) {
		s = TR(WX_STATE_IDLE, "Idle");
		*bg = ui_col.idle;
		*fg = ui_col.idle_fg;
		*solid_mono = false;
	} else if (!wx.link_known) {
		s = TR(WX_VALUE_LINK_UNKNOWN, "Unknown");
		*bg = ui_col.warn;
		*fg = ui_col.pill_dark_fg;
	} else if (wx.connected) {
		s = TR(WX_STATE_CONNECTED, "Connected");
		*bg = ui_col.rx;
		*fg = ui_col.pill_dark_fg;
	} else {
		s = TR(WX_STATE_DISCONNECTED, "Disconnected");
		*bg = ui_col.idle;
		*fg = ui_col.idle_fg;
		*solid_mono = false;
	}
	*word = s;
	if (gfx_bpp() == 1) {
		*fg = *solid_mono ? ui_col.pill_fg : ui_col.fg;
		*bg = *solid_mono ? ui_col.fg : ui_col.bg;
	} else if (*fg == *bg) {
		*fg = ui_col.pill_dark_fg;
	}
}

static bool wx_feedback(char *out, size_t cap, color_t *col)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	*col = ui_col.warn;
	if (waiting()) {
		switch (asked_cmd) {
		case YSF_WX_CONNECT:
			sb_str(&b, TR(WX_FB_CONNECTING, "Connecting "));
			sb_u32(&b, asked_arg, WX_ID_DIGITS);
			sb_str(&b, "...");
			return true;
		case YSF_WX_DISCONNECT:
			sb_str(&b, TR(WX_FB_DISCONNECTING, "Disconnecting..."));
			return true;
		case YSF_WX_DX:
			sb_str(&b, TR(WX_FB_CHECKING, "Checking node..."));
			return true;
		case YSF_WX_SEARCH:
			sb_str(&b, TR(WX_FB_SEARCHING, "Searching..."));
			return true;
		default:
			sb_str(&b, TR(WX_FB_LOADING, "Loading rooms..."));
			return true;
		}
	}
	if (no_answer()) {
		if (asked_cmd == YSF_WX_CONNECT && asked_arg != 0) {
			sb_str(&b, TR(WX_FB_NO_REPLY_CONN, "No reply: "));
			sb_u32(&b, asked_arg, WX_ID_DIGITS);
		} else if (asked_cmd == YSF_WX_DISCONNECT) {
			sb_str(&b, TR(WX_FB_NO_REPLY_DISC, "No reply: disconnect"));
		} else {
			sb_str(&b, TR(WX_FB_NO_REPLY_NODE, "No reply from node"));
		}
		return true;
	}
	if (link_fb == WX_FB_CONNECT_FAIL) {
		sb_str(&b, TR(WX_FB_CONN_FAILED, "Connect failed"));
		return true;
	}
	if (link_fb == WX_FB_STILL_CONNECTED) {
		sb_str(&b, TR(WX_FB_STILL_CONN, "Still connected"));
		return true;
	}
	if (wx.node_call[0] && !wx.link_known) {
		sb_str(&b, TR(WX_FB_UNKNOWN_LINK, "Link state unknown"));
		return true;
	}
	if (link_fb == WX_FB_CONNECTED) {
		*col = gfx_bpp() == 1 ? ui_col.fg : ui_col.rx;
		sb_str(&b, TR(WX_STATE_CONNECTED, "Connected"));
		return true;
	}
	if (link_fb == WX_FB_DISCONNECTED) {
		*col = gfx_bpp() == 1 ? ui_col.fg : ui_col.dim;
		sb_str(&b, TR(WX_STATE_DISCONNECTED, "Disconnected"));
		return true;
	}
	return false;
}

static void draw_fit_text(const font_t *f, int x, int y, int max_w, const char *s, color_t fg)
{
	if (max_w <= 0 || s[0] == '\0')
		return;
	if (gfx_text_width(f, s) <= max_w) {
		gfx_text(f, x, y, s, fg);
		return;
	}
	wx_draw_scratch_t *sc = ui_draw_scratch();
	gfx_text_fit(f, s, max_w, sc->c, sizeof sc->c);
	gfx_text(f, x, y, sc->c, fg);
}

static void wx_draw(void)
{
	wx_draw_scratch_t *sc = ui_draw_scratch();
	const ui_layout_t *L = &ui_layout;
	const font_t *f = L->small;
	int w = gfx_width();
	int h = gfx_height();
	bool compact = h <= 80;
	const radio_view_t *v = ui_view();

	gfx_clear(ui_col.bg);
	int y = ui_draw_top(v, &ui_st, tr(TRN(WX_TITLE, "WIRES-X")), NULL);
	int y_end = (ui_st.hints || ui_st.toast) ? L->hint_y : h;

	// --- Status card line 1: Node (left) + Connection state badge (right) ---
	const char *badge;
	color_t bbg, bfg;
	bool solid_mono;
	wx_state_badge(&badge, &bbg, &bfg, &solid_mono);
	int pad = f->w >= 8 ? 4 : 3;
	int bw = gfx_text_width(f, badge) + 2 * pad;
	int bx = w - bw;
	if (bx < 0)
		bx = 0;
	if (gfx_bpp() == 1 && !solid_mono) {
		gfx_text(f, bx + pad, y, badge, bfg);
	} else {
		gfx_pill(f, bx, y, f->h, badge, bfg, bbg);
	}

	int node_w = bx - 3;
	sbuf_t b;
	color_t nfg = wx.node_call[0] ? ui_col.fg : (gfx_bpp() == 1 ? ui_col.fg : ui_col.dim);
	if (!wx.node_call[0]) {
		sb_init(&b, sc->a, sizeof sc->a);
		sb_str(&b, TR(WX_BODY_NODE, "Node: "));
		sb_str(&b, "--");
	} else {
		// Pick the richest node label that fits beside the badge without middle-shortening
		const char *nm = wx.node_name[0] ? wx.node_name : wx.node_call;
		bool both = wx.node_name[0] && wx.node_call[0] && strcmp(wx.node_name, wx.node_call) != 0;
		sb_init(&b, sc->a, sizeof sc->a);
		sb_str(&b, TR(WX_BODY_NODE, "Node: "));
		sb_str(&b, nm);
		if (both) {
			sb_str(&b, " (");
			sb_str(&b, wx.node_call);
			sb_chr(&b, ')');
		}
		if (gfx_text_width(f, sc->a) > node_w && both) {
			sb_init(&b, sc->a, sizeof sc->a);
			sb_str(&b, nm);
			sb_str(&b, " (");
			sb_str(&b, wx.node_call);
			sb_chr(&b, ')');
		}
		if (gfx_text_width(f, sc->a) > node_w) {
			sb_init(&b, sc->a, sizeof sc->a);
			sb_str(&b, TR(WX_BODY_NODE, "Node: "));
			sb_str(&b, nm);
		}
		if (gfx_text_width(f, sc->a) > node_w) {
			sb_init(&b, sc->a, sizeof sc->a);
			sb_str(&b, nm);
		}
	}
	draw_fit_text(f, 1, y, node_w, sc->a, nfg);
	y += f->h + 1;

	// --- Status card line 2 (+ line 3 on handhelds): Current room & live feedback ---
	color_t fb_col = ui_col.warn;
	bool has_fb = wx_feedback(sc->b, sizeof sc->b, &fb_col);
	bool fb_override = compact && (waiting() || no_answer() || link_fb == WX_FB_CONNECT_FAIL ||
				       link_fb == WX_FB_STILL_CONNECTED);

	if (fb_override) {
		draw_fit_text(f, 1, y, w - 2, sc->b, gfx_bpp() == 1 ? ui_col.fg : fb_col);
		y += f->h + 1;
	} else {
		// Current room: name left, 5-digit ID right (with '*' marker when favorited)
		fav_load();
		uint32_t cur_id = parse_room_id(wx.room_id);
		bool is_fav = cur_id != 0 && fav_find(cur_id) >= 0;
		color_t rfg = ui_col.fg;
		char id_str[8];
		id_str[0] = '\0';
		sb_init(&b, sc->a, sizeof sc->a);
		if (!wx.node_call[0]) {
			rfg = gfx_bpp() == 1 ? ui_col.fg : ui_col.dim;
			sb_str(&b, TR(WX_BODY_ROOM, "Room: "));
			sb_str(&b, "--");
		} else if (!wx.link_known) {
			rfg = gfx_bpp() == 1 ? ui_col.fg : ui_col.warn;
			if (wx.room_name[0] || wx.room_id[0]) {
				sb_str(&b, compact ? TR(WX_BODY_ROOM_MAYBE, "Room? ") :
						     TR(WX_BODY_ROOM_REPORTED, "Reported: "));
				sb_str(&b, wx.room_name[0] ? wx.room_name : wx.room_id);
				if (wx.room_name[0] && wx.room_id[0])
					str_copy(id_str, sizeof id_str, wx.room_id);
			} else {
				sb_str(&b, TR(WX_FB_UNKNOWN_LINK, "Link state unknown"));
			}
		} else if (wx.connected) {
			if (is_fav)
				sb_str(&b, "* ");
			if (wx.room_name[0]) {
				sb_str(&b, wx.room_name);
				if (wx.room_id[0])
					str_copy(id_str, sizeof id_str, wx.room_id);
			} else if (wx.room_id[0]) {
				sb_str(&b, TR(WX_BODY_ROOM, "Room: "));
				sb_str(&b, wx.room_id);
			} else {
				sb_str(&b, TR(WX_STATE_CONNECTED, "Connected"));
			}
		} else {
			rfg = gfx_bpp() == 1 ? ui_col.fg : ui_col.dim;
			sb_str(&b, link_fb == WX_FB_DISCONNECTED ? TR(WX_STATE_DISCONNECTED, "Disconnected") :
								   TR(WX_VALUE_NOT_CONNECTED, "Not connected"));
		}
		int id_w = id_str[0] ? gfx_text_width(f, id_str) : 0;
		int room_w = w - 2 - (id_w ? id_w + f->w / 2 + 1 : 0);
		draw_fit_text(f, 1, y, room_w, sc->a, rfg);
		if (id_w)
			gfx_text(f, w - id_w - 1, y, id_str, gfx_bpp() == 1 ? ui_col.fg : ui_col.dim);
		y += f->h + 1;

		// Dedicated feedback line on taller handheld displays whenever an operation or state needs attention
		if (!compact && has_fb) {
			draw_fit_text(f, 1, y, w - 2, sc->b, gfx_bpp() == 1 ? ui_col.fg : fb_col);
			y += f->h + 1;
		}
	}

	gfx_hline(0, y, w, ui_col.line);
	y += compact ? 1 : 2;

	// --- Scrollable action list ---
	ui_frame_t *fr = ui_frame();
	uint16_t count = wx_count();
	int rows = (y_end - y) / L->row_h;
	if (rows < 1)
		rows = 1;
	uint16_t top = fr->top;
	if (fr->focus < top)
		top = fr->focus;
	if (fr->focus >= top + rows)
		top = (uint16_t)(fr->focus - rows + 1);
	if (top + rows > count)
		top = (uint16_t)(count > rows ? count - rows : 0);
	fr->top = top;

	int rpad = (L->row_h - f->h) / 2;
	for (int r = 0; r < rows && top + r < count; r++) {
		uint16_t i = (uint16_t)(top + r);
		memset(&sc->it, 0, sizeof sc->it);
		wx_item(i, &sc->it);
		int ry = y + r * L->row_h;
		bool focus = i == fr->focus;
		color_t fg = ui_col.fg;
		color_t vfg = gfx_bpp() == 1 ? ui_col.fg : ui_col.dim;
		if (focus) {
			color_t bg = (sc->it.flags & UI_ITEM_EDIT) ? ui_col.warn : ui_col.focus;
			gfx_fill(0, ry, w, L->row_h, bg);
			fg = gfx_bpp() == 1 ? ui_col.bg : (sc->it.flags & UI_ITEM_EDIT) ? ui_col.pill_dark_fg :
											  ui_col.focus_fg;
			vfg = fg;
		}
		int x = 1;
		if (gfx_bpp() == 1 && !focus)
			x = gfx_text(f, 0, ry + rpad, " ", fg);
		if (sc->it.flags & UI_ITEM_EDIT) {
			sb_init(&b, sc->a, sizeof sc->a);
			sb_chr(&b, '<');
			sb_str(&b, sc->it.value);
			sb_chr(&b, '>');
		} else {
			str_copy(sc->a, sizeof sc->a, sc->it.value);
		}
		int vw = sc->a[0] ? gfx_text_width(f, sc->a) : 0;
		int gap = f->w / 2 + 1;
		int lw = w - x - (vw ? vw + gap : 0);
		draw_fit_text(f, x, ry + rpad, lw, sc->it.label, fg);
		if (vw) {
			int right = x + gfx_text_width(f, sc->it.label) + gap + vw < w ? 1 : 0;
			gfx_text(f, w - vw - right, ry + rpad, sc->a, vfg);
		}
	}
	if (top > 0)
		gfx_fill(w - 3, y, 3, 2, ui_col.dim);
	if (top + rows < count)
		gfx_fill(w - 3, y + rows * L->row_h - 2, 3, 2, ui_col.dim);

	ui_draw_banner(&ui_st);
	ui_draw_bottom(&ui_st, wx_hint());
}

const ui_scr_def_t ui_rooms_screen = {
	.name = "rooms", .flags = SF_LIST | SF_FIELD | SF_HINT_FN, .prefix = TRN(WX_TITLE, "WIRES-X"),
	.count = wx_count, .item = wx_item, .select = wx_select, .key = wx_key,
	.draw = wx_draw, .hint_fn = wx_hint,
};

// --- Room list & search results (SCR_ROOM_LIST) ---

static bool list_more(void)
{
	return !wx.search && wx.rooms && wx.rooms_first + wx.rooms - 1u < wx.rooms_total;
}

static bool retry_list(void)
{
	return asking_list() && no_answer();
}

static uint16_t rooms_count(void)
{
	if (retry_list())
		return 1;
	if (asking_list() && waiting())
		return 0;
	return (uint16_t)(wx.rooms + (list_more() ? 1u : 0u));
}

static void rooms_item(uint16_t i, ui_item_t *it)
{
	if (retry_list()) {
		str_copy(it->label, sizeof it->label, TR(WX_ROW_RETRY, "Retry"));
		return;
	}
	if (i == wx.rooms) {
		str_copy(it->label, sizeof it->label, TR(WX_ROW_NEXT_PAGE, "Next page"));
		return;
	}
	ysf_wx_room_t r;
	if (!ui_svc_ysf_wx_room((uint8_t)i, &r))
		return;
	fav_load();
	uint32_t rid = parse_room_id(r.id);
	bool is_fav = rid != 0 && fav_find(rid) >= 0;
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	if (is_fav)
		sb_chr(&b, '*');
	sb_str(&b, r.name[0] ? r.name : r.id);
	sb_init(&b, it->value, sizeof it->value);
	sb_str(&b, r.id);
	sb_chr(&b, ' ');
	sb_u32(&b, r.users, 1);
}

static void rooms_retry(void)
{
	if (asked_cmd == YSF_WX_ALL) {
		send_cmd(YSF_WX_ALL, asked_list_first, NULL);
		return;
	}
#if CONFIG_CHANNEL_EDIT
	if (asked_cmd == YSF_WX_SEARCH && search_text[0] != '\0')
		send_cmd(YSF_WX_SEARCH, 0, search_text);
#endif
}

static void rooms_select(uint16_t i, bool hold)
{
	if (retry_list()) {
		if (!hold)
			rooms_retry();
		return;
	}
	if (i == wx.rooms) {
		send_cmd(YSF_WX_ALL, (uint32_t)wx.rooms_first + wx.rooms, NULL);
		ui_frame()->focus = ui_frame()->top = 0;
		return;
	}
	ysf_wx_room_t r;
	if (!ui_svc_ysf_wx_room((uint8_t)i, &r))
		return;
	uint32_t rid = parse_room_id(r.id);
	if (hold) {
		fav_toggle(rid, r.name);
		return;
	}
	if (rid && connect_room(rid, r.name))
		ui_pop();
}

static bool rooms_key(const input_event_t *ev)
{
	if (ev->action == ACT_CONTEXT && ev->gesture == GESTURE_PRESS) {
		if (retry_list() || (asking_list() && waiting()))
			return true;
		uint16_t i = ui_frame()->focus;
		ysf_wx_room_t r;
		if (i < wx.rooms && ui_svc_ysf_wx_room((uint8_t)i, &r))
			fav_toggle(parse_room_id(r.id), r.name);
		return true;
	}
	return false;
}

static const char *rooms_title(void)
{
	bool is_search = asked_cmd == YSF_WX_SEARCH || (wx.search && !asking_list());
	return is_search ? TR(WX_ROW_SEARCH, "Search") : TR(WX_ROW_ROOM_LIST, "Room list");
}

static const char *rooms_body(void)
{
	char *buf = ui_draw_scratch();
	sbuf_t b;
	sb_init(&b, buf, 48u);
	if (asking_list() && waiting()) {
		sb_str(&b, asked_cmd == YSF_WX_SEARCH ? TR(WX_BODY_SEARCHING, "Searching node...") :
							TR(WX_BODY_WAITING, "Waiting for the node..."));
	} else if (asking_list() && no_answer()) {
		sb_str(&b, TR(WX_STATE_NO_REPLY, "No reply"));
	} else if (!wx.rooms) {
		sb_str(&b, wx.search ? TR(WX_BODY_NOTHING_FOUND, "Nothing found") : TR(WX_BODY_NO_LIST, "No list yet"));
	} else {
		sb_u32(&b, wx.rooms_first, 1);
		sb_chr(&b, '-');
		sb_u32(&b, (uint32_t)wx.rooms_first + wx.rooms - 1u, 1);
		sb_str(&b, TR(WX_BODY_OF, " of "));
		sb_u32(&b, wx.rooms_total, 1);
	}
	return buf;
}

static const char *rooms_hint(void)
{
	if (retry_list())
		return TR(WX_HINT_RETRY, "OK retry  Back");
	return TR(WX_HINT_LIST,
		TEXT_ALT_OPEN "OK connect  # Fav  Back"
		TEXT_ALT_NEXT "OK connect  Back" TEXT_ALT_CLOSE);
}

const ui_scr_def_t ui_room_list_screen = {
	.name = "room-list", .flags = SF_LIST | SF_FIELD | SF_HINT_FN, .title = rooms_title,
	.count = rooms_count, .item = rooms_item, .select = rooms_select, .key = rooms_key,
	.body = rooms_body, .hint_fn = rooms_hint,
};

// --- Favorites screen (SCR_WX_FAV) ---

static bool fav_can_add_active(uint32_t *out_id, const char **out_name)
{
	fav_load();
	if (fav_count >= WX_FAV_MAX)
		return false;
	if (!active_room(out_id, out_name))
		return false;
	return fav_find(*out_id) < 0;
}

static uint16_t fav_screen_count(void)
{
	fav_load();
	uint32_t id = 0;
	const char *nm = NULL;
	return (uint16_t)(fav_count + (fav_can_add_active(&id, &nm) ? 1u : 0u));
}

static void fav_screen_item(uint16_t i, ui_item_t *it)
{
	fav_load();
	sbuf_t b;
	if (i < fav_count) {
		uint32_t id = fav_id((uint8_t)i);
		const char *nm = fav_name((uint8_t)i);
		sb_init(&b, it->label, sizeof it->label);
		if (nm[0]) {
			sb_name16(&b, nm);
		} else {
			sb_str(&b, TR(WX_BODY_ROOM, "Room: "));
			sb_u32(&b, id, WX_ID_DIGITS);
		}
		sb_init(&b, it->value, sizeof it->value);
		sb_u32(&b, id, WX_ID_DIGITS);
		return;
	}
	uint32_t id = 0;
	const char *nm = NULL;
	if (!fav_can_add_active(&id, &nm))
		return;
	sb_init(&b, it->label, sizeof it->label);
	sb_str(&b, TR(WX_ROW_ADD_FAV, "Save room"));
	sb_init(&b, it->value, sizeof it->value);
	if (nm != NULL && nm[0] != '\0')
		sb_str(&b, nm);
	else
		sb_u32(&b, id, WX_ID_DIGITS);
}

static void fav_clamp_focus(void)
{
	uint16_t n = fav_screen_count();
	if (ui_frame()->scr == SCR_WX_FAV && n != 0 && ui_frame()->focus >= n)
		ui_frame()->focus = (uint16_t)(n - 1u);
}

static void fav_screen_select(uint16_t i, bool hold)
{
	fav_load();
	if (i < fav_count) {
		uint32_t id = fav_id((uint8_t)i);
		const char *nm = fav_name((uint8_t)i);
		if (hold) {
			fav_toggle(id, nm);
			fav_clamp_focus();
			return;
		}
		if (connect_room(id, nm))
			ui_pop();
		return;
	}
	uint32_t id = 0;
	const char *nm = NULL;
	if (fav_can_add_active(&id, &nm))
		fav_toggle(id, nm);
}

static bool fav_screen_key(const input_event_t *ev)
{
	if (ev->action == ACT_CONTEXT && ev->gesture == GESTURE_PRESS) {
		fav_load();
		uint16_t i = ui_frame()->focus;
		if (i < fav_count) {
			fav_toggle(fav_id((uint8_t)i), fav_name((uint8_t)i));
			fav_clamp_focus();
		}
		return true;
	}
	return false;
}

static const char *fav_screen_hint(void)
{
	fav_load();
	if (fav_screen_count() == 0)
		return TR(HINT_BACK, "Back");
	if (ui_frame()->focus < fav_count)
		return TR(WX_HINT_FAV,
			TEXT_ALT_OPEN "OK connect  # Remove  Back"
			TEXT_ALT_NEXT "OK connect  Back" TEXT_ALT_CLOSE);
	return TR(WX_HINT_FAV_SAVE, "OK save  Back");
}

const ui_scr_def_t ui_wx_fav_screen = {
	.name = "wiresx-fav", .flags = SF_LIST | SF_FIELD | SF_HINT_FN,
	.prefix = TRN(WX_ROW_FAVORITES, "Favorites"),
	.count = fav_screen_count, .item = fav_screen_item, .select = fav_screen_select,
	.key = fav_screen_key, .empty = TRN(WX_EMPTY_FAV, "No favorites yet"),
	.hint_fn = fav_screen_hint,
};

// --- Recent rooms screen (SCR_WX_RECENT) ---

static uint16_t recent_screen_count(void)
{
	return recent_count;
}

static void recent_screen_item(uint16_t i, ui_item_t *it)
{
	if (i >= recent_count)
		return;
	fav_load();
	uint32_t id = recent_id((uint8_t)i);
	bool is_fav = fav_find(id) >= 0;
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	if (is_fav)
		sb_chr(&b, '*');
	if (recents[i].name[0]) {
		sb_name16(&b, recents[i].name);
	} else {
		sb_str(&b, TR(WX_BODY_ROOM, "Room: "));
		sb_u32(&b, id, WX_ID_DIGITS);
	}
	sb_init(&b, it->value, sizeof it->value);
	sb_u32(&b, id, WX_ID_DIGITS);
}

static void recent_screen_select(uint16_t i, bool hold)
{
	if (i >= recent_count)
		return;
	uint32_t id = recent_id((uint8_t)i);
	if (hold) {
		fav_toggle(id, recents[i].name);
		return;
	}
	if (connect_room(id, recents[i].name))
		ui_pop();
}

static bool recent_screen_key(const input_event_t *ev)
{
	if (ev->action == ACT_CONTEXT && ev->gesture == GESTURE_PRESS) {
		uint16_t i = ui_frame()->focus;
		if (i < recent_count)
			fav_toggle(recent_id((uint8_t)i), recents[i].name);
		return true;
	}
	return false;
}

static const char *recent_screen_hint(void)
{
	if (!recent_count)
		return TR(HINT_BACK, "Back");
	return TR(WX_HINT_LIST,
		TEXT_ALT_OPEN "OK connect  # Fav  Back"
		TEXT_ALT_NEXT "OK connect  Back" TEXT_ALT_CLOSE);
}

const ui_scr_def_t ui_wx_recent_screen = {
	.name = "wiresx-recent", .flags = SF_LIST | SF_FIELD | SF_HINT_FN,
	.prefix = TRN(WX_ROW_RECENT, "Recent rooms"),
	.count = recent_screen_count, .item = recent_screen_item, .select = recent_screen_select,
	.key = recent_screen_key, .empty = TRN(WX_EMPTY_RECENT, "No recent rooms yet"),
	.hint_fn = recent_screen_hint,
};

// --- Open entry point ---

void ui_rooms_open(void)
{
	if (ui_view()->ch.mode != RADIO_MODE_YSF) {
		ui_toast(TR(WX_TOAST_YSF_ONLY, "WIRES-X needs a YSF channel"));
		return;
	}
	ui_svc_ysf_wx_state(&wx);
	fav_load();
	asked_cmd = YSF_WX_NONE;
	link_fb = WX_FB_NONE;
	timed_out = false;
	id_editing = id_step = dg_editing = false;
	ui_push(SCR_ROOMS, 0);
}
#endif
