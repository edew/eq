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

#ifndef CONSOLE_H
#define CONSOLE_H

//
// console
//

constexpr int32_t CONSOLE_TEXT_SIZE = 16384;

typedef struct {
    char text[CONSOLE_TEXT_SIZE];
    int32_t current; // line where next message will be printed
    int32_t x;       // offset in current line for next print
    int32_t display; // bottom of console displays this line
} console_t;

extern console_t console_main;
extern console_t console_chat;
extern console_t *console_active; // point to either console_main or console_chat

extern int32_t console_or_mask;

extern int32_t console_lines_total;
extern bool console_initialized;
extern uint8_t *console_characters;
extern int32_t console_notify_lines; // scan lines to clear for notify lines

void console_character_draw(int32_t x, int32_t line, int32_t number);

void console_resize_check(void);
void console_initialize(void);
void console_draw(int32_t lines);
void console_print(char *text);
__attribute__((format(printf, 1, 2))) void console_printf_safe(const char *format, ...);
void console_notify_draw(void);
void console_notify_clear(void);

void console_notify_box(char *text); // during startup for sound / cd warnings

#endif // CONSOLE_H
