/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What Calendar's files ask of its windows: nothing. */
#pragma once
Occ selected;
void window_refresh(void) {}
void window_status(const char *m, gboolean e) { (void)m; (void)e; }
void window_sync(gboolean f) { (void)f; }
void window_reload_calendars(void) {}
void window_reload_all(void) {}
void editor_event_gone(Event *e) { (void)e; }
