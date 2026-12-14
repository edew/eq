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

#ifndef KEYS_H
#define KEYS_H

//
// these are the key numbers that should be passed to key_event
//
constexpr int32_t COMMAND_LINE_MAX = 256;

constexpr int32_t KEY_TAB = 9;
constexpr int32_t KEY_ENTER = 13;
constexpr int32_t KEY_ESCAPE = 27;
constexpr int32_t KEY_SPACE = 32;

// normal keys should be passed as lowercased ascii

constexpr int32_t KEY_BACKSPACE = 127;
constexpr int32_t KEY_UP_ARROW = 128;
constexpr int32_t KEY_DOWN_ARROW = 129;
constexpr int32_t KEY_LEFT_ARROW = 130;
constexpr int32_t KEY_RIGHT_ARROW = 131;

constexpr int32_t KEY_ALT = 132;
constexpr int32_t KEY_CONTROL = 133;
constexpr int32_t KEY_SHIFT = 134;
constexpr int32_t KEY_F1 = 135;
constexpr int32_t KEY_F2 = 136;
constexpr int32_t KEY_F3 = 137;
constexpr int32_t KEY_F4 = 138;
constexpr int32_t KEY_F5 = 139;
constexpr int32_t KEY_F6 = 140;
constexpr int32_t KEY_F7 = 141;
constexpr int32_t KEY_F8 = 142;
constexpr int32_t KEY_F9 = 143;
constexpr int32_t KEY_F10 = 144;
constexpr int32_t KEY_F11 = 145;
constexpr int32_t KEY_F12 = 146;
constexpr int32_t KEY_INSERT = 147;
constexpr int32_t KEY_DELETE = 148;
constexpr int32_t KEY_PAGE_DOWN = 149;
constexpr int32_t KEY_PAGE_UP = 150;
constexpr int32_t KEY_HOME = 151;
constexpr int32_t KEY_END = 152;

constexpr int32_t KEY_PAUSE = 255;

//
// mouse buttons generate virtual keys
//
constexpr int32_t KEY_MOUSE_1 = 200;
constexpr int32_t KEY_MOUSE_2 = 201;
constexpr int32_t KEY_MOUSE_3 = 202;

//
// joystick buttons
//
constexpr int32_t KEY_JOYSTICK_1 = 203;
constexpr int32_t KEY_JOYSTICK_2 = 204;
constexpr int32_t KEY_JOYSTICK_3 = 205;
constexpr int32_t KEY_JOYSTICK_4 = 206;

//
// aux keys are for multi-buttoned joysticks to generate so they can use
// the normal binding process
//
constexpr int32_t KEY_AUXILIARY_1 = 207;
constexpr int32_t KEY_AUXILIARY_2 = 208;
constexpr int32_t KEY_AUXILIARY_3 = 209;
constexpr int32_t KEY_AUXILIARY_4 = 210;
constexpr int32_t KEY_AUXILIARY_5 = 211;
constexpr int32_t KEY_AUXILIARY_6 = 212;
constexpr int32_t KEY_AUXILIARY_7 = 213;
constexpr int32_t KEY_AUXILIARY_8 = 214;
constexpr int32_t KEY_AUXILIARY_9 = 215;
constexpr int32_t KEY_AUXILIARY_10 = 216;
constexpr int32_t KEY_AUXILIARY_11 = 217;
constexpr int32_t KEY_AUXILIARY_12 = 218;
constexpr int32_t KEY_AUXILIARY_13 = 219;
constexpr int32_t KEY_AUXILIARY_14 = 220;
constexpr int32_t KEY_AUXILIARY_15 = 221;
constexpr int32_t KEY_AUXILIARY_16 = 222;
constexpr int32_t KEY_AUXILIARY_17 = 223;
constexpr int32_t KEY_AUXILIARY_18 = 224;
constexpr int32_t KEY_AUXILIARY_19 = 225;
constexpr int32_t KEY_AUXILIARY_20 = 226;
constexpr int32_t KEY_AUXILIARY_21 = 227;
constexpr int32_t KEY_AUXILIARY_22 = 228;
constexpr int32_t KEY_AUXILIARY_23 = 229;
constexpr int32_t KEY_AUXILIARY_24 = 230;
constexpr int32_t KEY_AUXILIARY_25 = 231;
constexpr int32_t KEY_AUXILIARY_26 = 232;
constexpr int32_t KEY_AUXILIARY_27 = 233;
constexpr int32_t KEY_AUXILIARY_28 = 234;
constexpr int32_t KEY_AUXILIARY_29 = 235;
constexpr int32_t KEY_AUXILIARY_30 = 236;
constexpr int32_t KEY_AUXILIARY_31 = 237;
constexpr int32_t KEY_AUXILIARY_32 = 238;

// JACK: Intellimouse(c) Mouse Wheel Support

constexpr int32_t KEY_MOUSE_WHEEL_UP = 239;
constexpr int32_t KEY_MOUSE_WHEEL_DOWN = 240;

typedef enum {
    KEY_DESTINATION_GAME,
    KEY_DESTINATION_CONSOLE,
    KEY_DESTINATION_MESSAGE,
    KEY_DESTINATION_MENU
} key_destination_t;

extern key_destination_t key_destination;
extern char *key_bindings[256];
extern int32_t key_repeats[256];
extern int32_t key_count; // incremented every key event
extern int32_t key_last_press;

extern char chat_buffer[];
extern int32_t chat_buffer_length;
extern bool chat_team;

void key_event(int32_t key, bool down);
void key_initialize(void);
void key_bindings_write(FILE *file);
void key_binding_set(int32_t key_number, const char *binding);
void key_states_clear(void);

extern char key_lines[32][COMMAND_LINE_MAX];
extern int32_t key_line_position;
extern int32_t edit_line;

#endif // KEYS_H
