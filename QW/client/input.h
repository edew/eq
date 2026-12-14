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
#ifndef INPUT_H
#define INPUT_H

// input.h -- external (non-keyboard) input devices

void input_initialize(void);

void input_shutdown(void);

void input_commands_process(void);
// oportunity for devices to stick commands on the script buffer

void input_move(user_command_t *command);
// add additional movement on top of the keyboard move cmd

void input_mode_changed(void);
// called whenever screen dimensions change

void input_mouse_simulate(int32_t delta_x, int32_t delta_y);
// mouse movement supplied by the simulator

#endif // INPUT_H
