// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The channel form's Zones field: one box for each zone, ticked when the channel is in it. The form changes nothing
// until Save: pick.chosen holds the zones ticked, and the caller joins or leaves each one in the same undo step
// (codeplug/zones.js). A zone that already holds LIMITS.zoneChannels channels refuses the tick and says so.

import { h } from "../flasher/dom.js";
import { LIMITS } from "../codeplug/records.js";

// pick: { channel, chosen: Set of zones }; the caller makes it from the zones that hold the channel now
export function zonePick(zones, channel) {
	return { channel, chosen: new Set(zones.filter((z) => z.channels.includes(channel))) };
}

// The zones that would pass the limit if the form were saved now
const overfull = (zones, pick) => zones.filter((z) => pick.chosen.has(z) && !z.channels.includes(pick.channel) && z.channels.length >= LIMITS.zoneChannels);

export function zonesField(zones, t, pick) {
	const max = LIMITS.zoneChannels;
	const refused = h("p", { class: "notice bad form-zones-note", role: "status", hidden: true });
	// a zone's count as it will be after Save
	const count = (z) => {
		const now = z.channels.includes(pick.channel), after = pick.chosen.has(z);
		return z.channels.length + (after === now ? 0 : after ? 1 : -1);
	};
	const boxes = zones.map((z, i) => {
		const id = `f-zone-${i}`;
		const input = h("input", { type: "checkbox", id });
		input.checked = pick.chosen.has(z);
		const n = h("span", { class: "form-zone-count" });
		const label = h("label", { for: id, class: "form-zone" }, input, h("span", { class: "form-zone-name" }, z.name), n);
		const draw = () => {
			const c = count(z);
			n.textContent = t("editor.members.count", { n: c, max });
			label.className = c >= max && !pick.chosen.has(z) ? "form-zone is-full" : "form-zone";
		};
		input.addEventListener("change", () => {
			if (input.checked && !z.channels.includes(pick.channel) && z.channels.length >= max) {
				input.checked = false;
				refused.textContent = t("editor.zones.full", { name: z.name, max });
				refused.hidden = false;
				refused.scrollIntoView?.({ block: "nearest" });
				return;
			}
			refused.hidden = true;
			input.checked ? pick.chosen.add(z) : pick.chosen.delete(z);
			draw();
		});
		draw();
		return label;
	});
	const row = h("div", { class: "form-zones" },
		zones.length ? h("div", { class: "form-zone-list" }, ...boxes) : h("p", { class: "small muted" }, t("editor.zones.none")),
		refused);
	return {
		key: "zones",
		type: "custom",
		render: () => row,
		parse: () => overfull(zones, pick).map((z) => t("editor.zones.full", { name: z.name, max })),
	};
}
