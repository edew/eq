/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// screen.h

#ifndef SCREEN_H
#define SCREEN_H

void screen_initialize(void);

void screen_update(void);

void screen_size_up(void);
void screen_size_down(void);
void screen_console_bring_down(void);
void screen_center_print(char *string);

void screen_loading_plaque_begin(void);
void screen_loading_plaque_end(void);

[[nodiscard]] int32_t screen_modal_message(const char *text);

extern float screen_console_current;
extern float screen_console_lines; // lines of console to display

extern int32_t screen_full_update; // set to 0 to force full redraw
extern int32_t status_bar_lines;

extern int32_t clear_notify; // set to 0 whenever notify text is drawn
extern bool screen_disabled_for_loading;
extern bool screen_skip_update;

extern console_variable_t screen_view_size;

// only the refresh window will be updated unless these variables are flagged
extern int32_t screen_copy_top;
extern int32_t screen_copy_everything;

extern bool block_drawing;

void screen_update_whole(void);

extern float screen_center_time_off;

#endif
