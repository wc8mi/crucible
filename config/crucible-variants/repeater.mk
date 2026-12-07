# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
## title: Repeater
## summary: For an MMDVM repeater or hotspot with Pi-Star or MMDVMHost. Leaves out P25, NXDN, YSF, M17, D-STAR, APRS and scan.
##
## A Crucible release variant (make VARIANT=repeater), for the radios crucible.toml [[variants]] names
## (docs/crucible/adr/013-md9600-repeater-image.md). Unlike RadioFoundry's variants (config/variants/), it also turns
## switches on: it is read before the board's config.mk and config/crucible.mk, so its ?= wins over both. It lives in
## its own folder so that RadioFoundry's site, which shows config/variants/ as presets of every radio, never lists it.

# On: the radio as the RF modem for MMDVMHost over USB, one radio as a simplex hotspot or SFR, two as a duplex repeater
CONFIG_HOTSPOT ?= y
CONFIG_HOTSPOT_SPLIT ?= y
CONFIG_SFR ?= y

# The hotspot carries DMR only: these modes would be radio modes only (the owner, 2026-12-04)
CONFIG_P25 ?= n
CONFIG_NXDN ?= n
CONFIG_YSF ?= n
CONFIG_M17 ?= n
CONFIG_DSTAR ?= n
# and the hotspot's M17, NXDN, YSF and D-STAR modes with them (they follow their modes anyway; said here so they stay out if one comes back)
CONFIG_HOTSPOT_M17 ?= n
CONFIG_HOTSPOT_NXDN ?= n
CONFIG_HOTSPOT_YSF ?= n
CONFIG_HOTSPOT_DSTAR ?= n

# Not repeater work
CONFIG_APRS ?= n
CONFIG_SATELLITE_TLE ?= n
CONFIG_GPS_SKY ?= n
CONFIG_GPS_UTM ?= n

# A repeater stays on its channel
CONFIG_SCAN ?= n
CONFIG_DUAL_WATCH ?= n
CONFIG_ZONE_PRIORITY ?= n

# The Pi does the network, and the host link is the hotspot's
CONFIG_DMR_IP_GATEWAY ?= n
CONFIG_USB_NETWORK ?= n
CONFIG_NET_TCP ?= n
CONFIG_DMR_UDP_COMPRESS ?= n

# Radio-side DMR features a repeater modem does not use
CONFIG_DMR_PRIVACY ?= n
CONFIG_DMR_AES ?= n
CONFIG_DMR_TMS ?= n
CONFIG_DMR_ARS ?= n
CONFIG_DMR_LRRP ?= n
CONFIG_DMR_GPS ?= n
CONFIG_DMR_SMS ?= n
CONFIG_DMR_ROAMING ?= n

# Handheld and operator features
CONFIG_VOICE_PROMPTS ?= n
CONFIG_MIC_TEST ?= n
CONFIG_MIC_AUTO ?= n
CONFIG_RSSI_GRAPH ?= n
CONFIG_MDC1200 ?= n
CONFIG_SQL_TONE_HOLD ?= n
CONFIG_BATTERY_SAVE ?= n
CONFIG_VOX ?= n
