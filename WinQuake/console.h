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

//
// console
//
#ifndef CONSOLE_H
#define CONSOLE_H

extern int32_t console_lines_total;
extern int32_t console_back_scroll;
extern bool console_forced_up; // because no entities to refresh
extern bool console_initialized;
extern uint8_t *console_characters;
extern int32_t console_notify_lines; // scan lines to clear for notify lines

void console_character_draw(int32_t center_x, int32_t line, int32_t number);

void console_resize_check(void);
void console_initialize(void);
void console_draw(int32_t lines, bool draw_input);
void console_print(char *text);
__attribute__((format(printf, 1, 2))) void console_printf(const char *format, ...);
__attribute__((format(printf, 1, 2))) void console_debug_printf(const char *format, ...);
__attribute__((format(printf, 1, 2))) void console_printf_safe(const char *format, ...);
void console_notify_draw(void);
void console_notify_clear(void);

void console_notify_box(char *text); // during startup for sound / cd warnings

#endif
