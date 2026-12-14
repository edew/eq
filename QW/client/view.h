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
#ifndef VIEW_H
#define VIEW_H

// view.h

extern console_variable_t view_gamma;
extern console_variable_t lcd_x;
extern float view_blend[4];

void view_initialize(void);
[[nodiscard]] float view_roll_from_velocity_calculate(vector_3_t angles, vector_3_t velocity);

extern console_variable_t crosshair;
extern console_variable_t crosshair_color;
extern console_variable_t client_crosshair_x;
extern console_variable_t client_crosshair_y;

#endif // VIEW_H
