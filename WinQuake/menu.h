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
// the net drivers should just set the apropriate bits in menu_active_network,
// instead of having the menu code look through their internal tables
//
#ifndef MENU_H
#define MENU_H

constexpr int32_t MENU_NETWORK_IPX = 1;
constexpr int32_t MENU_NETWORK_TCP = 2;

extern int32_t menu_active_network;

//
// menus
//
void menu_initialize(void);
void menu_key_down(int32_t key);
void menu_draw(void);

extern bool menu_return_on_error;
extern char menu_return_reason[32];
void menu_picture_draw(int32_t x, int32_t y, quake_picture_t *picture);

enum menu_state_t {
    MENU_STATE_NONE,
    MENU_STATE_MAIN,
    MENU_STATE_SINGLE_PLAYER,
    MENU_STATE_LOAD,
    MENU_STATE_SAVE,
    MENU_STATE_MULTIPLAYER,
    MENU_STATE_SETUP,
    MENU_STATE_NETWORK,
    MENU_STATE_OPTIONS,
    MENU_STATE_VIDEO,
    MENU_STATE_KEYS,
    MENU_STATE_HELP,
    MENU_STATE_QUIT,
    MENU_STATE_SERIAL_CONFIGURATION,
    MENU_STATE_MODEM_CONFIGURATION,
    MENU_STATE_LAN_CONFIGURATION,
    MENU_STATE_GAME_OPTIONS,
    MENU_STATE_SEARCH,
    MENU_STATE_SLIST
};

extern menu_state_t menu_state;
extern menu_state_t menu_return_state;

#endif
