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

#ifndef CD_AUDIO_H
#define CD_AUDIO_H

[[nodiscard]] int32_t cd_audio_initialize(void);
void cd_audio_play(uint8_t track, bool looping);
void cd_audio_stop(void);
void cd_audio_pause(void);
void cd_audio_resume(void);
void cd_audio_shutdown(void);
void cd_audio_update(void);

#endif // CD_AUDIO_H
